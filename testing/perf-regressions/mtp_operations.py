from common import check, section

mtp = 'plugins/mtp/src/MTPPlugin.cpp'
check('MTP local overwrite approval and sticky size checks', r'''
#include <cassert>
#include <cstdint>
#include <string>
#include <sys/stat.h>
#include <fstream>
#include "utils/src/StagedFile.cpp"
int walks;
uint64_t LocalRecursiveSize(std::string){++walks;return 42;}
uint64_t size(bool overwrite_all, bool skip_all, bool newer_all, bool rename_all) {
    std::string localPath="path";struct stat fs{};fs.st_mode=S_IFDIR;
''' + section(mtp,'uint64_t dst_show = S_ISDIR(fs.st_mode)', 'auto view_new =') + r'''
    return dst_show;
}
ApprovedDestination mtp_approval(const struct stat &fs) {
    enum {DL_OVERWRITE};
    struct {int decision=DL_OVERWRITE;ApprovedDestination approved;} pi;
''' + section(mtp,'if (pi.decision == DL_OVERWRITE) pi.approved =', 'if (pi.decision == DL_OVERWRITE &&') + r'''
    return pi.approved;
}
int main(int argc, char **argv){
    assert(argc==2 && !chdir(argv[1]));
    std::ofstream("dest") << "old";
    struct stat st{};
    assert(!lstat("dest",&st));
    StagedFile transfer("dest",mtp_approval(st));
    assert(transfer);
    std::ofstream(transfer.Path()) << "download";
    std::ofstream("dest") << "newer";
    assert(!transfer.Publish() && errno==ESTALE);
    std::string value;
    assert(std::ifstream("dest") >> value && value=="newer");

    assert(size(false,false,false,false)==42);
    for(int mask=1;mask<16;++mask)size(mask&1,mask&2,mask&4,mask&8);
    assert(walks==1);
}
''')
