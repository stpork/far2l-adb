from common import check, section

adb = 'plugins/adb/src/ADBPlugin.cpp'
check('ADB local overwrite choices', r'''
#include <cassert>
#include <memory>
#include <string>
#include <set>
#include <unordered_set>
#include "utils/src/StagedFile.cpp"
#include <fstream>
enum {CA_SKIP,CA_RENAME,CA_ABORT,CA_NEWER,CA_PROCEED};
struct ADBDevice{};
struct ProgressState{};
int choice, last_error;
#define WINPORT(name) name
void SetLastError(int err){last_error=err;}
std::wstring StrMB2Wide(const std::string& p){return {p.begin(),p.end()};}
void FillFileMeta(std::shared_ptr<ADBDevice>,std::string,bool,uint64_t&,int64_t&){}
int MakeOverwriteViewer(std::shared_ptr<ADBDevice>,std::string,bool){return 0;}
int CheckOverwrite(std::wstring,bool,bool,int&,ProgressState&,uint64_t,int64_t,uint64_t,int64_t,int,int){return choice;}
std::string FindFreeLocalName(std::string path,std::unordered_set<std::string>* reserved){
    return reserved->insert(path+".new").second ? path+".new" : "";
}
''' + section(adb,'static ApprovedDestination ApprovePullTarget(', '// The batch runs serially.') + r'''
int main(int argc, char **argv){
    assert(argc==2 && !chdir(argv[1]));
    std::ofstream("dest") << "old";
    struct stat prior{};
    assert(!lstat("dest",&prior));
    StagedFile transfer("dest",ApprovePullTarget(prior));
    assert(transfer);
    std::ofstream(transfer.Path()) << "download";
    std::ofstream("dest") << "newer";
    assert(!transfer.Publish() && errno==ESTALE);
    std::string value;
    assert(std::ifstream("dest") >> value && value=="newer");
    assert(!mkdir("container",0700));
    struct stat dir{};
    assert(!lstat("container",&dir));
    auto approved=ApprovePullTarget(dir);
    std::ofstream("container/child") << "sibling";
    assert(approved.Matches("container"));
    struct stat st{};st.st_ino=12;
    int mode=0,act=-1;
    std::set<std::pair<dev_t,ino_t>> original;
    std::unordered_set<std::string> planned;
    std::string name;
    auto run=[&](int decision){
        choice=decision; ApprovedDestination replace;
        return PlanLocalConflict({},"src","dst",false,true,st,mode,act,replace,name,planned,original);
    };
    assert(!run(CA_ABORT) && run(CA_SKIP) && original.empty());
    assert(run(CA_RENAME) && name=="dst.new" && run(CA_RENAME) && act==CA_SKIP);
    assert(run(CA_NEWER) && !run(CA_PROCEED) && last_error==EEXIST);
}
''')

check('ADB debug log reads the original response bytes',r'''
#include <cassert>
#include <string>
#include <string_view>
#include <vector>
std::vector<std::string_view> logged;
std::string EscapeForLog(std::string_view s,size_t){logged.push_back(s);return {};}
void DBG(const char*,...){}
int main(){
    for(size_t length:{0,25,400,401,1000000}){
        std::string raw="start"+std::string(length,'x')+"end";
        size_t sp=0,content_start=5,end_pos=5+length;
        logged.clear();
''' + section('plugins/adb/src/ADBShell.cpp','    // Raw bytes between START/END', '#endif') + r'''
        assert(logged.size()==(length>400?2:1));
        if(!length){assert(logged.front().empty());continue;}
        assert(logged.front().data()==raw.data()+5);
        assert(logged.front().size()==(length>400?200:length));
        if(length>400)assert(logged.back().data()==raw.data()+end_pos-200 && logged.back().size()==200);
    }
}
''')

check('ADB deferred copies and moves share the destination directory',r'''
#include <cassert>
#include <functional>
#include <memory>
#include <string>
#include <vector>
struct ProgressTracker {
    int skips=0;
    void PinNearDone(){}
    void MarkSkipped(){++skips;}
    bool Aborted(){return false;}
};
struct WorkUnit {
    std::wstring display_name;
    bool is_directory;
    uint64_t total_bytes,total_files;
    std::function<int(ProgressTracker&)> execute;
};
struct Device {
    const std::string* directory;
    bool moving;
    int calls=0;
    int invoke(bool move,const std::string& path,const std::string& target){
        assert(move==moving && &target==directory);
        assert(path=="src/"+std::to_string(calls++));
        return calls==8 ? EIO : 0;
    }
    template<class F> int CopyRemote(const std::string& path,const std::string& dst,F){return invoke(false,path,dst);}
    template<class F> int MoveRemote(const std::string& path,const std::string& dst,F){return invoke(true,path,dst);}
    template<class... T> int CopyRemoteAs(T&&...){assert(false);}
    template<class... T> int MoveRemoteAs(T&&...){assert(false);}
};
struct Pairs{int Add(std::string,std::string){return 0;}int Check(size_t){return -1;}};
template<class F> int ReplaceAdbObject(Device&,std::string,std::string,bool,F fn,bool* retry,bool){
    *retry=true;return fn();
}
std::string AsideName(std::string name){return name+".old";}
std::wstring StrMB2Wide(const std::string& s){return {s.begin(),s.end()};}
namespace ADBUtils {
''' + section('plugins/adb/src/ADBDevice.cpp','std::string JoinPath(', 'void TrimTrailingNewlines(') + r'''
}
struct Item{std::string name;bool is_dir=false;uint64_t size=10;};
struct Totals{uint64_t total_bytes,total_files;};
Totals ComputeUnitTotals(std::string,bool,uint64_t size,int){return {size,1};}
int main(){
    for(bool move_cap:{false,true}){
        const std::string srcDir="src",dstDir(1024,'x');
        auto srcAdb=std::make_shared<Device>(Device{&dstDir,move_cap}),dstAdb=srcAdb;
        std::vector<Item> items;
        for(int i=0;i<64;++i)items.push_back({std::to_string(i)});
        std::vector<bool> skip(64),overwrite(64),only_newer(64);
        std::vector<std::string> rename_override(64);
        std::vector<size_t> fallback;
        auto* fallback_ptr=&fallback;
        int dirInfo=0,lastErr=0;auto* lastErr_ptr=&lastErr;
        const bool rename_mode_cap=false;
        Pairs newer;
        auto resolveDst=[&](size_t,const Item& it){return dstDir+"/"+it.name;};
        std::vector<WorkUnit> units;
''' + section(adb,'\t\tunits.reserve(items.size());','\t\tif (!units.empty()) {') + r'''
        auto queued=units;
        units.clear();
        ProgressTracker tr;
        for(auto& u:queued)assert(u.execute(tr)==0);
        assert(srcAdb->calls==64 && lastErr==EIO && tr.skips==1 && fallback==std::vector<size_t>{7});
    }
}
''')
