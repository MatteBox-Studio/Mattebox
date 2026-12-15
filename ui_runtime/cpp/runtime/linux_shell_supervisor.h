#pragma once

#if defined(Q_OS_LINUX) || defined(__linux__)
#include <cerrno>
#include <csignal>
#include <sys/prctl.h>
#include <sys/wait.h>
#include <unistd.h>

namespace LinuxShellSupervisor {
inline volatile sig_atomic_t workerPid=0;
inline volatile sig_atomic_t cancelled=0;
inline void cancel(int){
    cancelled=1;
    const auto pid=workerPid;
    if(pid>0)::kill(-pid_t(pid),SIGKILL);
}

// Called before Qt startup in a dedicated helper process. The child is the
// group leader; waitid(WNOWAIT) pins its identity until its group is retired.
inline int run(const char *program,char *const arguments[],pid_t expectedParent=0){
    workerPid=0;cancelled=0;
    struct sigaction action{};action.sa_handler=cancel;sigemptyset(&action.sa_mask);
    if(sigaction(SIGTERM,&action,nullptr)<0)return 125;
    struct sigaction childAction{};childAction.sa_handler=SIG_DFL;sigemptyset(&childAction.sa_mask);
    if(sigaction(SIGCHLD,&childAction,nullptr)<0)return 125;
    sigset_t unblocked{};sigemptyset(&unblocked);sigaddset(&unblocked,SIGTERM);
    if(sigprocmask(SIG_UNBLOCK,&unblocked,nullptr)<0)return 125;
    const auto parent=getppid();
    if(expectedParent>0 && parent!=expectedParent)return 125;
    if(prctl(PR_SET_PDEATHSIG,SIGTERM)<0 || getppid()!=parent)return 125;
    const auto supervisor=getpid();const auto pid=fork();
    if(pid<0)return 125;
    if(pid==0){
        if(setpgid(0,0)<0 || prctl(PR_SET_PDEATHSIG,SIGKILL)<0 || getppid()!=supervisor)_exit(125);
        execv(program,arguments);_exit(127);
    }
    workerPid=pid;
    if(setpgid(pid,pid)<0 && errno!=EACCES && errno!=ESRCH){::kill(pid,SIGKILL);}
    if(cancelled)::kill(-pid,SIGKILL);
    ::close(STDIN_FILENO);::close(STDOUT_FILENO);::close(STDERR_FILENO);
    siginfo_t info{};int result;
    do{result=waitid(P_PID,id_t(pid),&info,WEXITED|WNOWAIT);}while(result<0 && errno==EINTR);
    if(result<0)return 125;
    ::kill(-pid,SIGKILL);
    sigset_t blocked{};sigemptyset(&blocked);sigaddset(&blocked,SIGTERM);sigprocmask(SIG_BLOCK,&blocked,nullptr);
    workerPid=0;int status=0;pid_t waited;
    do{waited=waitpid(pid,&status,0);}while(waited<0 && errno==EINTR);
    if(waited!=pid)return 125;
    if(WIFEXITED(status))return WEXITSTATUS(status);
    return WIFSIGNALED(status)?128+WTERMSIG(status):125;
}
}
#endif
