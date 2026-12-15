#include "linux_shell_supervisor.h"
#include <climits>
#include <cstdlib>

int main(int argc,char **argv){
    if(argc!=3)return 125;
    char *end=nullptr;const auto parent=std::strtol(argv[1],&end,10);
    if(!end||*end||parent<=0||parent>INT_MAX)return 125;
    char *arguments[]{argv[2],const_cast<char *>("--file-shell-artwork-host"),nullptr};
    return LinuxShellSupervisor::run(argv[2],arguments,pid_t(parent));
}
