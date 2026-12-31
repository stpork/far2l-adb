'''Run the production ADB metadata path against local files or a read-only Android target.'''
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / 'perf-regressions'))
from common import ROOT, check, section

device = 'plugins/adb/src/ADBDevice.cpp'
plugin = 'plugins/adb/src/ADBPlugin.cpp'
shell = (ROOT / 'plugins/adb/src/ADBShell.cpp').read_text()
source = r'''
#include <cassert>
#include <charconv>
#include <ctime>
#include <fstream>
#include <sys/stat.h>
#include "plugins/adb/src/ADBShell.h"
#define DBG(...) ((void)0)
namespace ADBUtils {
''' + section(device,'std::string ShellQuote(', '// "drwxr-xr-x"') + r'''
}
''' + shell[shell.index('// Standard library includes'):].replace('#include "ADBDevice.h"', '') + r'''
struct ADBDevice {
    ADBShell shell;
    size_t calls=0;
    explicit ADBDevice(const std::string& serial):shell(serial){}
    std::string RunShellCommand(const std::string& cmd){
        assert(cmd.size()<=8192);
        ++calls;
        return shell.shellCommand(cmd);
    }
    int LastShellExitCode(){return shell.lastExitCode();}
''' + section('plugins/adb/src/ADBDevice.h','    struct Destination {','    bool FileExists(') + r'''
};
''' + section(device,'bool ADBDevice::QueryDestinations(', 'bool ADBDevice::FileExists(') + section(
    plugin,'class NewerPairs', '// mkdir -p on host') + r'''
constexpr int kClockSkewWarnSec=86400,kClockSkewWarnThrottleSec=60;
''' + section(plugin,'static uint64_t GetAdbSize(', '// Overwrite-dialog viewer:') + section(
    plugin,'static void FillFileMeta(', 'static ApprovedDestination ApprovePullTarget(') + r'''
void compare(std::shared_ptr<ADBDevice> source,std::shared_ptr<ADBDevice> target,
             size_t count,bool batch,bool dialog){
    auto& src=*source;
    auto& dst=*target;
    src.calls=dst.calls=0;
    const auto start=std::chrono::steady_clock::now();
    NewerPairs pairs(src,dst);
    const std::string from="/system/bin/sh",to="/system/bin/toybox";
    // Include the reads performed to populate the conflict dialog before
    // choosing only-newer. No human interaction time or file writes.
    if(dialog)for(size_t i=0;i<count;++i){
        uint64_t a=0,b=0;
        int64_t s=0,d=0;
        FillFileMeta(source,from,false,a,s);
        FillFileMeta(target,to,false,b,d);
        assert(a && b && s>0 && d>0 && s<=d);
    }
    if(batch)for(size_t i=0;i<count;++i)pairs.Add(from,to);
    for(size_t i=0;i<count;++i){
        if(batch)assert(pairs.Check(i)==-1);
        else {
            const auto s=GetAdbMtime(src,from),d=GetAdbMtime(dst,to);
            assert(s>0 && d>0 && s<=d);
        }
    }
    const auto elapsed=std::chrono::steady_clock::now()-start;
    assert(src.calls==dst.calls && src.calls==(batch?(count+63)/64:count)+(dialog?2*count:0));
    printf("%s pairs=%zu commands=%zu time_ms=%.2f\n",batch?"batch":"single",count,
           src.calls+dst.calls,std::chrono::duration<double,std::milli>(elapsed).count());
    fflush(stdout);
}
int main(int argc,char** argv){
    assert(chdir(argv[1])==0);
    if(argc==3){
        ADBDevice device(argv[2]);
        std::vector<std::string> paths;
        for(int i=0;i<129;++i)paths.push_back(i%2?"/system/bin/sh":"/system/bin/toybox");
        std::vector<ADBDevice::Destination> out;
        if(!device.QueryDestinations(paths,out) || out.size()!=paths.size() || device.calls!=3)
            return 2;
        for(size_t i=0;i<out.size();++i)
            if(!out[i].size || out[i].version.empty() || out[i].version!=out[i%2].version)return 3;
        if(device.CheckDestination(paths.front(),out.front())!=0)return 4;
        auto stale=out.front();
        stale.version+="changed";
        if(device.CheckDestination(paths.front(),stale)!=EBUSY)return 5;
        if(!device.QueryDestinations({paths.front(),"/system/bin/far2l missing ' probe",paths.back()},out)
                || out.size()!=3 || !out[1].version.empty() || !out[0].size || !out[2].size)return 6;
        puts("ADB device: ordered metadata, missing path and stale destination passed");
        return 0;
    }
    if(argc==6){
        auto src=std::make_shared<ADBDevice>(argv[2]),dst=std::make_shared<ADBDevice>(argv[2]);
        const bool dialog=atoi(argv[5]);
        // Warm both persistent shells. Read only the two fixed system files.
        auto s=GetAdbMtime(*src,"/system/bin/sh"),d=GetAdbMtime(*dst,"/system/bin/toybox");
        if(s<=0 || d<=0 || s>d){fprintf(stderr,"Target does not fit the skip workload\n");return 2;}
        for(int i=0;i<atoi(argv[4]);++i){
            compare(src,dst,atoi(argv[3]),i%2!=0,dialog);
            compare(src,dst,atoi(argv[3]),i%2==0,dialog);
        }
        return 0;
    }
    assert(argc==2);
    // Exercise the real persistent shell and parser without accessing adb in CI.
    _adbPath="./local-shell";
    std::ofstream(_adbPath)<<"#!/bin/sh\nPATH=.:/bin:/usr/bin exec /bin/sh\n";
    std::ofstream("stat")<<"#!/bin/sh\nprintf . >>calls\n"
#ifdef __APPLE__
        "shift 3\nexec /usr/bin/stat -f '%d:%i:%z:%m:%c' \"$@\"\n";
#else
        "exec /usr/bin/stat \"$@\"\n";
#endif
    assert(!chmod("stat",0700));
    assert(!chmod(_adbPath.c_str(),0700));
    const std::string older="a ' $", newer="b with spaces";
    std::ofstream(older)<<"a";
    std::ofstream(newer)<<"b";
    timespec times[2]={{100,0},{100,0}};
    assert(!utimensat(AT_FDCWD,older.c_str(),times,0));
    ADBDevice a(""),b("");
    NewerPairs skip(a,b);
    for(int i=0;i<129;++i)skip.Add(older,newer);
    for(int i=0;i<129;++i)assert(skip.Check(i)==-1);
    struct stat calls{};
    assert(a.calls==3 && b.calls==3 && !stat("calls",&calls) && calls.st_size==6);
    NewerPairs copy(a,b);
    copy.Add(newer,older);copy.Add(newer,older);
    assert(copy.Check(0)==0);
    std::ofstream(older)<<"replacement";
    assert(copy.Check(1)==EBUSY);
    assert(a.calls==4 && b.calls==6);
    NewerPairs unknown(a,b);unknown.Add("missing",older);
    assert(unknown.Check(0)==EIO);
    std::vector<ADBDevice::Destination> mixed;
    assert(a.QueryDestinations({older,"missing",newer},mixed) && mixed.size()==3);
    assert(mixed[0].size==11 && mixed[1].version.empty() && mixed[2].size==1);
    const std::string quoted(200,'\'');
    std::ofstream(quoted)<<"x";
    std::vector<ADBDevice::Destination> out;
    a.calls=0;
    assert(a.QueryDestinations(std::vector<std::string>(17,quoted),out));
    assert(out.size()==17 && a.calls==3);
    assert(!a.QueryDestinations({std::string(2000,'\'')},out) && a.calls==3);
}
'''


def regression():
    check('ADB only-newer shell batches, quoting, limits, missing and changed targets', source)


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--serial', required=True, help='Android device or emulator from adb devices')
    parser.add_argument('--probe', action='store_true', help='read-only device validation without timing')
    parser.add_argument('--pairs', type=int, default=1000)
    parser.add_argument('--runs', type=int, default=3)
    parser.add_argument('--include-dialog-metadata',action='store_true',
                        help='Also time size and date reads for both dialog rows')
    args = parser.parse_args()
    if not args.serial or min(args.pairs,args.runs) < 1:
        parser.error('Supply a serial and positive counts')
    with tempfile.TemporaryDirectory() as tmp:
        cpp = Path(tmp)/'bench.cpp'
        exe = Path(tmp)/'bench'
        cpp.write_text(source)
        subprocess.run([os.environ.get('CXX','clang++'), '-std=c++17','-O2','-I'+str(ROOT),
                        str(cpp),'-o',str(exe),'-lutil','-pthread'],check=True)
        command = [str(exe), tmp, args.serial]
        if not args.probe:
            command.extend([str(args.pairs), str(args.runs), str(int(args.include_dialog_metadata))])
        subprocess.run(command, check=True, timeout=90 if args.probe else 60+args.runs*args.pairs)
