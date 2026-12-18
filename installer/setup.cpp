#include <windows.h>
#include <commctrl.h>
#include <tlhelp32.h>
#include <bcrypt.h>
#include <shellapi.h>
#include <algorithm>
#include <filesystem>
#include <memory>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

#pragma comment(linker,"/manifestdependency:\"type='win32' name='Microsoft.Windows.Common-Controls' version='6.0.0.0' processorArchitecture='*' publicKeyToken='6595b64144ccf1df' language='*'\"")
namespace fs=std::filesystem;
using std::wstring;
using Bytes=std::string;
namespace {
const wchar_t title[]=L"TempoAxis  " TA_VERSION L"   ·   乐谱时间尺";
const char magic[]="TempoAxis / windows-x64 / receipt v1";
struct Failure {int code;wstring message;};
[[noreturn]]void fail(int code,const wstring &text){throw Failure{code,text};}
[[noreturn]]void osError(const fs::path &file,DWORD error=GetLastError()){
    fail(5,L"无法写入或读取以下文件。\n"+file.wstring()+L"\n\nWindows 错误 "+std::to_wstring(error));
}
class Handle {
    HANDLE h;
public:
    explicit Handle(HANDLE v):h(v){}
    Handle(const Handle&)=delete;
    Handle& operator=(const Handle&)=delete;
    ~Handle(){if(h!=INVALID_HANDLE_VALUE && h)CloseHandle(h);}
    operator HANDLE()const{return h;}
};
fs::path folder(const wchar_t *name) {
    wchar_t value[32768];
    const DWORD n=GetEnvironmentVariableW(name,value,32768);
    if(!n || n>=32768 || !fs::path(value).is_absolute())
        fail(5,L"没有找到当前 Windows 用户的应用数据目录。");
    return fs::path(value);
}
struct Paths {
    fs::path home=folder(L"LOCALAPPDATA")/L"TempoAxis";
    fs::path root=home/L"Runtime";
    fs::path hooks=folder(L"APPDATA")/L"Blackmagic Design/DaVinci Resolve/Support/Fusion/Scripts";
    const fs::path receipt=root/L"installed.v1";
    const std::vector<fs::path> files={
        root/L"TempoAxis.dll",root/L"Bridge.lua",root/L"Calibrations.json",
        root/L"THIRD-PARTY.txt",hooks/L"Utility/TempoAxis.lua",hooks/L"TempoAxis.scriptlib"
    };
};
bool resolveRunning(){
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS,0));
    if(snapshot==INVALID_HANDLE_VALUE)fail(5,L"无法检查 Resolve 是否已经退出。");
    PROCESSENTRY32W e{};e.dwSize=sizeof(e);
    if(!Process32FirstW(snapshot,&e))fail(5,L"无法读取当前的进程列表。");
    do {if(_wcsicmp(e.szExeFile,L"Resolve.exe")==0)return true;}while(Process32NextW(snapshot,&e));
    return false;
}
Bytes payload(int id){
    HRSRC r=FindResourceW(nullptr,MAKEINTRESOURCEW(id),RT_RCDATA);
    HGLOBAL g=r?LoadResource(nullptr,r):nullptr;
    const void *data=g?LockResource(g):nullptr;
    DWORD n=r?SizeofResource(nullptr,r):0;
    if(!data||!n)fail(5,L"安装包不完整，请重新解压。");
    return {static_cast<const char*>(data),n};
}
Bytes sha256(const Bytes &data){
    BCRYPT_ALG_HANDLE algo=nullptr;
    unsigned char buf[32]={};
    if(BCryptOpenAlgorithmProvider(&algo,BCRYPT_SHA256_ALGORITHM,nullptr,0))
        fail(5,L"SHA-256 不可用。");
    const auto result=BCryptHash(algo,nullptr,0,
        reinterpret_cast<PUCHAR>(const_cast<char*>(data.data())),ULONG(data.size()),buf,sizeof(buf));
    BCryptCloseAlgorithmProvider(algo,0);
    if(result)fail(5,L"无法计算文件校验值。");
    const char alphabet[]="0123456789abcdef";
    Bytes hex;
    for(auto c:buf){hex+=alphabet[c>>4];hex+=alphabet[c&15];}
    return hex;
}
using Content=std::optional<Bytes>;
void guardPath(const fs::path &path,bool directory) {
    auto a=GetFileAttributesW(path.c_str());
    if(a==INVALID_FILE_ATTRIBUTES){
        auto e=GetLastError();
        if(e==ERROR_FILE_NOT_FOUND || e==ERROR_PATH_NOT_FOUND)return;
        osError(path,e);
    }
    if((a&FILE_ATTRIBUTE_REPARSE_POINT) || bool(a&FILE_ATTRIBUTE_DIRECTORY)!=directory)
        fail(3,L"路径类型冲突，已保留原有内容。\n"+path.wstring());
}
Content read(const fs::path &path){
    guardPath(path,false);
    Handle h(CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ,nullptr,OPEN_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
    if(h==INVALID_HANDLE_VALUE) {
        const auto e=GetLastError();
        if(e==ERROR_FILE_NOT_FOUND||e==ERROR_PATH_NOT_FOUND)return std::nullopt;
        osError(path,e);
    }
    LARGE_INTEGER n{};
    if(!GetFileSizeEx(h,&n))osError(path);
    if(n.QuadPart>16*1024*1024)fail(3,L"同名文件大小异常，已保留。\n"+path.wstring());
    Bytes out(size_t(n.QuadPart),'\0');
    DWORD count=0;
    if(!ReadFile(h,out.data(),DWORD(out.size()),&count,nullptr)||count!=out.size())osError(path);
    return out;
}
void writeOne(const fs::path &path,const Content &data){
    if(!data){
        if(!DeleteFileW(path.c_str())){
            const auto e=GetLastError();
            if(e!=ERROR_FILE_NOT_FOUND && e!=ERROR_PATH_NOT_FOUND)osError(path,e);
        }
        return;
    }
    auto dir=path.parent_path();
    fs::create_directories(dir);
    wchar_t scratch[MAX_PATH]={};
    if(dir.native().size()>=MAX_PATH-14 || !GetTempFileNameW(dir.c_str(),L"TAX",0,scratch))osError(dir);
    try{
        {
            Handle f(CreateFileW(scratch,GENERIC_WRITE,0,nullptr,TRUNCATE_EXISTING,FILE_ATTRIBUTE_NORMAL,nullptr));
            if(f==INVALID_HANDLE_VALUE)osError(path);
            DWORD count=0;
            if(!WriteFile(f,data->data(),DWORD(data->size()),&count,nullptr)||count!=data->size()||!FlushFileBuffers(f))
                osError(path);
        }
        if(read(scratch)!=data)fail(5,L"暂存文件校验失败。\n"+path.wstring());
        if(!MoveFileExW(scratch,path.c_str(),MOVEFILE_REPLACE_EXISTING|MOVEFILE_WRITE_THROUGH))osError(path);
    }catch(...){DeleteFileW(scratch);throw;}
}
struct Change {fs::path path;Content before,after;};
void apply(const std::vector<Change>&plan){
    size_t i=0;
    try{
        for(const auto &c:plan){
            if(read(c.path)!=c.before)fail(3,L"安装期间文件已被其他程序修改。\n"+c.path.wstring());
            if(c.before!=c.after)writeOne(c.path,c.after);
            ++i;
            if(read(c.path)!=c.after)fail(5,L"文件校验失败。\n"+c.path.wstring());
        }
    }catch(...){
        bool ok=true;
        while(i>0){
            const auto &c=plan[--i];
            if(c.before==c.after)continue;
            try {
                if(read(c.path)==c.after)writeOne(c.path,c.before);
                else ok=false;
            } catch(...){ok=false;}
        }
        if(!ok)fail(5,L"无法完全还原文件，请保持 Resolve 关闭并检查插件目录。");
        throw;
    }
}
// A running host can retain a mapped DLL. Only stage the DLL when all
// other payloads and the installation mode already match.
int stageRuntime(const Paths &paths,std::vector<Change> plan){
    if(plan.size()!=paths.files.size()+1 || !plan.front().before || !plan.back().before)return 4;
    for(size_t i=1;i+1<plan.size();++i)
        if(plan[i].before!=plan[i].after)return 4;
    if(plan.front().before==plan.front().after)
        return plan.back().before==plan.back().after?0:4;
    const auto folder=paths.home/L"Backups";
    guardPath(folder,true);
    auto &dll=plan.front();
    const auto digest=sha256(*dll.before);
    const auto backup=folder/(L"TempoAxis-"+wstring(digest.begin(),digest.end())+L".dll.bak");
    guardPath(backup,false);
    if(read(backup))fail(3,L"备份已存在，已保留文件。请退出 Resolve 后运行常规安装。");
    if(read(dll.path)!=dll.before || read(paths.receipt)!=plan.back().before)
        fail(3,L"当前安装在升级前发生变化，操作已取消。");
    fs::create_directories(folder);
    if(!MoveFileExW(dll.path.c_str(),backup.c_str(),MOVEFILE_WRITE_THROUGH))osError(dll.path);
    try {
        if(read(backup)!=dll.before)fail(3,L"备份校验失败。");
        dll.before.reset();
        apply(plan);
    } catch(...) {
        // apply() restores all successfully committed changes before returning.
        // Never overwrite a third-party file created concurrently.
        if(!MoveFileExW(backup.c_str(),dll.path.c_str(),MOVEFILE_WRITE_THROUGH))
            fail(5,L"升级中断，原版保留在 "+backup.wstring());
        throw;
    }
    return 0;
}
int run(const Paths &paths,bool uninstall,bool manual,bool check,bool stage){
    guardPath(paths.home,true);guardPath(paths.root,true);guardPath(paths.hooks,true);
    const auto installed=read(paths.receipt);
    guardPath(paths.hooks/L"Utility",true);
    std::vector<Bytes> previous;
    if(installed){
        std::istringstream in(*installed);
        Bytes line;
        if(!std::getline(in,line)||line!=magic)fail(3,L"未识别安装记录，文件已保留。");
        while(std::getline(in,line)){
            if(line.size()!=64||line.find_first_not_of("0123456789abcdef")!=Bytes::npos)
                fail(3,L"安装记录有误，文件已保留。");
            previous.push_back(line);
        }
        if(previous.size()!=paths.files.size())fail(3,L"安装记录与当前版本不兼容。");
    }
    std::vector<Change> plan;
    Bytes receipt=Bytes(magic)+"\n";
    for(size_t j=0;j<paths.files.size();++j){
        const auto &path=paths.files[j];
        const auto bytes=payload(201+int(j));
        if((check || stage) && installed && j+1==paths.files.size())manual=previous[j]==Bytes(64,'0');
        const bool skip=manual && j+1==paths.files.size();
        receipt+=(skip?Bytes(64,'0'):sha256(bytes))+"\n";
        const auto old=read(path);
        if(old && *old!=bytes && (!installed||sha256(*old)!=previous[j]))
            fail(3,L"以下同名文件来自其他安装或已被修改。为保留原文件，本次操作已停止。\n\n"+path.wstring());
        if(check && (skip ? bool(old) : (!old || *old!=bytes)))return 2;
        plan.push_back({path,old,(uninstall||skip)?Content{}:Content{bytes}});
    }
    if(check)return installed && *installed==receipt?0:2;
    if(uninstall && !installed){
        if(std::any_of(plan.begin(),plan.end(),[](const Change &c){return bool(c.before);}))
            fail(3,L"缺少安装记录，文件已保留。可以先用同一版安装包修复。");
        return 0;
    }
    plan.push_back({paths.receipt,installed,uninstall?Content{}:Content{receipt}});
    if(stage)return stageRuntime(paths,std::move(plan));
    if(uninstall)std::reverse(plan.begin(),plan.end());
    else std::iter_swap(plan.end()-1,plan.end()-2); // Publish the startup hook last.
    apply(plan);
    if(uninstall)RemoveDirectoryW(paths.root.c_str()); // Only succeeds if empty.
    return 0;
}
int choose(const Paths &p){
    const TASKDIALOG_BUTTON buttons[]={
        {101,L"安装或更新\n添加检查器中的“乐谱”标签和可点击的小节时间尺"},
        {103,L"仅手动加载\n进入剪辑页后，从工作区的脚本菜单打开 TempoAxis"},
        {102,L"卸载\n保留每条时间线的乐谱设置和工程中的标记"}
    };
    TASKDIALOGCONFIG d{};
    d.cbSize=sizeof(d);d.dwFlags=TDF_USE_COMMAND_LINKS|TDF_ALLOW_DIALOG_CANCELLATION|TDF_SIZE_TO_CONTENT;
    d.dwCommonButtons=TDCBF_CANCEL_BUTTON;d.pszWindowTitle=title;
    d.pszMainInstruction=L"TempoAxis  ·  DaVinci Resolve 剪辑页";
    d.pszContent=L"适用于 Windows x64，目标版本为 Resolve Studio 21.0.0。\n请先保存工程并退出 Resolve。安装仅对当前用户生效。";
    d.pszExpandedInformation=p.root.c_str();
    d.pszExpandedControlText=L"收起安装路径";d.pszCollapsedControlText=L"查看安装路径";
    d.pszFooter=L"本插件使用 Resolve 随附的 Qt 5.15.2 和本地脚本接口。";
    d.pButtons=buttons;d.cButtons=3;d.nDefaultButton=101;
    int button=0;
    if(FAILED(TaskDialogIndirect(&d,&button,nullptr,nullptr)))fail(5,L"无法显示安装窗口。");
    return button;
}
}
int WINAPI wWinMain(HINSTANCE,HINSTANCE,PWSTR,int){
    bool interactive=true;
    try{
        int argc=0;auto argv=CommandLineToArgvW(GetCommandLineW(),&argc);
        if(!argv)return 5;
        const wstring action=argc>=2?argv[1]:L"";LocalFree(argv);
        interactive=argc==1;
        const bool check=action==L"--check";
        const bool stage=action==L"--stage";
        if(!interactive && (argc!=2 || (!check && !stage && action!=L"--install" && action!=L"--manual" && action!=L"--uninstall")))return 64;
        Handle lock(CreateMutexW(nullptr,TRUE,L"Local\\TempoAxis.Setup.x64.v1"));
        if(!lock || GetLastError()==ERROR_ALREADY_EXISTS)fail(6,L"另一个安装窗口正在运行。");
        Paths paths;
        const int choice=interactive?choose(paths):action==L"--uninstall"?102:action==L"--manual"?103:101;
        if(choice!=101 && choice!=102 && choice!=103)return 0;
        const bool uninstall=choice==102;
        const bool manual=choice==103;
        if(!check && !stage){
            while(resolveRunning()){
                if(!interactive)return 4;
                if(MessageBoxW(nullptr,L"Resolve 正在运行。请先保存工程并退出 Resolve，然后点“重试”。",
                                  title,MB_RETRYCANCEL|MB_ICONINFORMATION)!=IDRETRY)return 4;
            }
        }
        const int code=run(paths,uninstall,manual,check,stage);
        if(interactive && !code){
            MessageBoxW(nullptr,uninstall?
                L"已卸载 TempoAxis。\n时间线设置、已有段落标记和乐谱文件均已保留。":manual?
                L"已安装手动加载版本。每次打开 Resolve 后，在剪辑页执行“工作区 → 脚本 → TempoAxis”。\n然后选择音频片段，打开“检查器 → 乐谱”。":
                L"TempoAxis 已安装并通过文件校验。\n\n打开 Resolve 的剪辑页，选择音频片段，打开“检查器 → 乐谱”，导入 MSCZ 后启用乐谱模式。",
                title,MB_OK|MB_ICONINFORMATION);
        }
        return code;
    }catch(const Failure &e){
        if(interactive)MessageBoxW(nullptr,e.message.c_str(),title,MB_ICONERROR);
        return e.code;
    }catch(...){
        if(interactive)MessageBoxW(nullptr,L"安装操作失败。请检查插件目录的读写权限和可用空间。",title,MB_ICONERROR);
        return 5;
    }
}
