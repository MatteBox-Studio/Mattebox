#include "job_lifecycle.h"
#include "install_transaction.h"
#include "process_barrier.h"
#include "signature.h"
#include <algorithm>
#include <set>
#include <vector>

namespace NativeUpdate {
namespace fs=std::filesystem;
namespace {
bool fail(std::string *error,const std::string &value){if(error)*error=value;return false;}
struct Job {fs::path path;fs::file_time_type time;bool recorded=false;};
bool scan(const fs::path &root,std::vector<Job> *jobs,std::string *error){
    const auto directory=updateJobsDirectory(root);
    if(!root.is_absolute()||!plainPath(directory,true))return fail(error,"Unsafe update job directory");
    if(!fs::exists(accessPath(directory)))return true;
    size_t count=0;
    for(const auto &entry:fs::directory_iterator(accessPath(directory))){
        if(++count>1024)return fail(error,"Update job inventory exceeds bound");
        const auto id=entry.path().filename().u8string();
        if(!validUpdateJobId(id))continue;
        if(!plainPath(entry.path())||!entry.is_directory())return fail(error,"Unsafe update job entry");
        const auto result=entry.path()/"result";const bool recorded=fs::exists(accessPath(result));
        if(recorded&&(!plainPath(result)||!fs::is_regular_file(accessPath(result))||fs::file_size(accessPath(result))>16384))
            return fail(error,"Unsafe update outcome record");
        jobs->push_back({entry.path(),fs::last_write_time(accessPath(recorded?result:entry.path())),recorded});
    }
    std::sort(jobs->begin(),jobs->end(),[](const Job &a,const Job &b){return a.time!=b.time?a.time>b.time:a.path>b.path;});
    return true;
}
}
bool validUpdateJobId(const std::string &id){return id.size()==32&&id.find_first_not_of("0123456789abcdef")==std::string::npos;}
fs::path updateJobsDirectory(const fs::path &root){return updateDirectory(root)/"jobs";}
std::optional<UpdateOutcome> latestUpdateOutcome(const fs::path &root,std::string *error){
    try{
        std::vector<Job> jobs;if(!scan(root,&jobs,error))return {};
        for(const auto &job:jobs)if(job.recorded){
            std::string raw;if(!readBounded(job.path/"result",16384,&raw,error))return {};
            UpdateOutcome result;result.jobId=job.path.filename().u8string();
            result.noticeId=result.jobId+":"+UpdateSignature::sha256Data(raw);
            const auto end=raw.find_last_not_of(" \r\n");
            if(end==std::string::npos){result.status="interrupted";result.detail="Update interrupted before completion";return result;}
            raw.resize(end+1);const auto separator=raw.find('\n');
            result.status=raw.substr(0,separator);
            if(result.status!="applied"&&result.status!="failed"&&result.status!="applied-start-failed"){
                fail(error,"Unknown update outcome record");return {};
            }
            if(separator!=std::string::npos)result.detail=raw.substr(separator+1);
            return result;
        }
    }catch(const fs::filesystem_error &exception){fail(error,exception.what());}
    return {};
}
bool collectFinishedUpdateJobs(const fs::path &root,const InstallLock &lock,std::string *error){
    if(!lock.acquired()||lock.directory()!=updateDirectory(root).lexically_normal())return fail(error,"Update collection requires its installation lock");
    try{
        std::vector<Job> jobs;if(!scan(root,&jobs,error))return false;
        const bool noRuntime=runtimeQuiescent(root,nullptr);
        size_t retained=0;
        const std::set<std::string> files{"manifest","signature","authorize","authorize.tmp","exit-ready","exit-ready.tmp","worker","worker.exe","result.tmp","presentation","history-target","complete-payload","installed-supersession.json"};
        for(const auto &job:jobs){
            // A live preparer has no terminal receipt. Never collect it merely
            // because another runtime requested maintenance. The installation
            // lock excludes the active native updater and protects terminal jobs.
            std::string receipt;
            if(job.recorded&&!readBounded(job.path/"result",16384,&receipt,error))return false;
            const auto state=receipt.substr(0,receipt.find('\n'));
            const bool terminal=state=="applied"||state=="failed"||state=="applied-start-failed";
            if(!terminal&&!noRuntime)continue;
            // Retain only the latest diagnostic result; history has its own owner.
            if(!job.recorded||retained>=1){if(!removeOwnedTree(job.path,error))return false;continue;}
            ++retained;std::vector<fs::path> directories,regular;
            for(const auto &entry:fs::directory_iterator(accessPath(job.path))){
                const auto name=entry.path().filename().u8string();if(name=="result")continue;
                if(!plainPath(entry.path()))return fail(error,"Unsafe job collection descendant");
                if(name=="payload"&&entry.is_directory())directories.push_back(entry.path());
                else if(files.count(name)&&entry.is_regular_file())regular.push_back(entry.path());
                else return fail(error,"Unknown job collection content");
            }
            for(const auto &directory:directories)if(!removeOwnedTree(directory,error))return false;
            for(const auto &file:regular)if(!removeOwnedFile(file,error))return false;
        }
        return true;
    }catch(const fs::filesystem_error &exception){return fail(error,exception.what());}
}
}
