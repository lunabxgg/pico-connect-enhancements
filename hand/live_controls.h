#pragma once
struct LiveControls {
    bool enabled=true,leftDashboard=true,leftGrip=true,rightTrigger=true,rightGrip=true;
    bool blockOtherDashboard=true,gripIncludeIndex=true,tiltEnabled=true,clickStabilize=true;
    uint64_t leftHoldMs=1000;
    double tiltDegrees=5,leftPalmUpAngle=55;
    std::wstring revision;
    bool operator==(const LiveControls& b) const {
        return enabled==b.enabled&&leftDashboard==b.leftDashboard&&leftGrip==b.leftGrip&&rightTrigger==b.rightTrigger&&rightGrip==b.rightGrip&&
            blockOtherDashboard==b.blockOtherDashboard&&gripIncludeIndex==b.gripIncludeIndex&&tiltEnabled==b.tiltEnabled&&clickStabilize==b.clickStabilize&&
            leftHoldMs==b.leftHoldMs&&tiltDegrees==b.tiltDegrees&&leftPalmUpAngle==b.leftPalmUpAngle;
    }
};
inline LiveControls sanitizeControls(LiveControls c) {
    c.leftHoldMs=std::min<uint64_t>(c.leftHoldMs,3000);
    c.tiltDegrees=handfilter::bounded(c.tiltDegrees,5,-45,45);
    c.leftPalmUpAngle=handfilter::bounded(c.leftPalmUpAngle,55,15,75);
    return c;
}
inline std::wstring driverConfigPath(const wchar_t* name) {
    HMODULE self=nullptr; wchar_t path[32768]{};
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS|GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
        reinterpret_cast<LPCWSTR>(&driverConfigPath),&self);
    GetModuleFileNameW(self,path,32768);
    std::wstring p(path); return p.substr(0,p.find_last_of(L"\\/")+1)+name;
}
// Read one complete file snapshot. The panel replaces the file atomically,
// so a frame never combines half of the old settings with half of the new.
class ControlsIni {
    std::unordered_map<std::wstring,std::wstring> values;
    static std::wstring trim(std::wstring s) {
        const auto first=s.find_first_not_of(L" \t\r\n\xfeff");
        return first==std::wstring::npos?L"":s.substr(first,s.find_last_not_of(L" \t\r\n")-first+1);
    }
public:
    bool loaded=false;
    explicit ControlsIni(const std::wstring& path) {
        HANDLE file=CreateFileW(path.c_str(),GENERIC_READ,FILE_SHARE_READ|FILE_SHARE_WRITE|FILE_SHARE_DELETE,nullptr,OPEN_EXISTING,0,nullptr);
        if(file==INVALID_HANDLE_VALUE) return;
        DWORD size=GetFileSize(file,nullptr),read=0;
        if(size>65536) { CloseHandle(file); return; }
        std::string bytes(size,'\0'); bool ok=ReadFile(file,bytes.data(),size,&read,nullptr)!=0; CloseHandle(file);
        if(!ok||read!=size) return;
        int count=MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),int(size),nullptr,0);
        if(count<=0) return;
        std::wstring text(count,L'\0'); MultiByteToWideChar(CP_UTF8,MB_ERR_INVALID_CHARS,bytes.data(),int(size),text.data(),count);
        std::wstring section;
        for(size_t start=0;start<text.size();) {
            auto end=text.find(L'\n',start); if(end==std::wstring::npos) end=text.size();
            auto line=trim(text.substr(start,end-start)); start=end+1;
            if(line.empty()||line[0]==L';'||line[0]==L'#') continue;
            if(line.front()==L'['&&line.back()==L']') { section=line.substr(1,line.size()-2); continue; }
            auto split=line.find(L'='); if(split==std::wstring::npos) continue;
            values[section+L"/"+trim(line.substr(0,split))]=trim(line.substr(split+1));
        }
        loaded=true;
    }
    std::wstring value(const wchar_t* section,const wchar_t* key) const {
        auto i=values.find(std::wstring(section)+L"/"+key); return i==values.end()?L"":i->second;
    }
    double number(const wchar_t* section,const wchar_t* key,double fallback,double lo,double hi) const {
        auto s=value(section,key); if(s.empty()) return fallback;
        wchar_t* end=nullptr; double v=std::wcstod(s.c_str(),&end);
        return end!=s.c_str()&&!*end&&std::isfinite(v)?std::clamp(v,lo,hi):fallback;
    }
    bool flag(const wchar_t* section,const wchar_t* key,bool fallback) const {
        auto s=value(section,key); return s==L"1"?true:s==L"0"?false:fallback;
    }
};
inline void overlayControls(const ControlsIni& ini,LiveControls& c,handfilter::Config& f) {
    c.enabled=ini.flag(L"Controls",L"Enabled",c.enabled);
    c.leftDashboard=ini.flag(L"Controls",L"LeftDashboard",c.leftDashboard);
    c.leftGrip=ini.flag(L"Controls",L"LeftGrip",c.leftGrip);
    c.rightTrigger=ini.flag(L"Controls",L"RightTrigger",c.rightTrigger);
    c.rightGrip=ini.flag(L"Controls",L"RightGrip",c.rightGrip);
    c.gripIncludeIndex=ini.flag(L"Controls",L"GripIncludeIndex",c.gripIncludeIndex);
    c.blockOtherDashboard=ini.flag(L"Controls",L"BlockOtherDashboard",c.blockOtherDashboard);
    c.leftHoldMs=uint64_t(ini.number(L"Controls",L"LeftHoldMs",c.leftHoldMs,0,3000));
    c.leftPalmUpAngle=ini.number(L"Controls",L"LeftPalmUpAngle",c.leftPalmUpAngle,15,75);
    c.tiltEnabled=ini.flag(L"Pose",L"TiltEnabled",c.tiltEnabled);
    c.clickStabilize=ini.flag(L"Controls",L"ClickStabilize",c.clickStabilize);
    c.tiltDegrees=ini.number(L"Pose",L"TiltDegrees",c.tiltDegrees,-45,45);
    c.revision=ini.value(L"Controls",L"Revision");
    f.enabled=ini.flag(L"HandFilter",L"Enabled",f.enabled);
    f.positionMinCutoff=ini.number(L"HandFilter",L"PositionMinCutoff",f.positionMinCutoff,.5,15);
    f.positionBeta=ini.number(L"HandFilter",L"PositionBeta",f.positionBeta,0,100);
    f.rotationMinCutoff=ini.number(L"HandFilter",L"RotationMinCutoff",f.rotationMinCutoff,.5,15);
    f.rotationBeta=ini.number(L"HandFilter",L"RotationBeta",f.rotationBeta,0,30);
    f.derivativeCutoff=ini.number(L"HandFilter",L"DerivativeCutoff",f.derivativeCutoff,.1,10);
    f.velocityCutoff=ini.number(L"HandFilter",L"VelocityCutoff",f.velocityCutoff,1,30);
    f.maxCutoff=ini.number(L"HandFilter",L"MaxCutoff",f.maxCutoff,15,60);
    c=sanitizeControls(c); f=handfilter::sanitize(f);
}
#ifdef GESTURE_TESTING
static LiveControls testLiveControls;
#endif
inline LiveControls readLiveControls(handfilter::Config& filter) {
    LiveControls c;
#ifdef GESTURE_TESTING
    c=testLiveControls;
#else
    ControlsIni ini(driverConfigPath(L"codex-controls.ini")); overlayControls(ini,c,filter);
#endif
    c=sanitizeControls(c); filter.enabled=filter.enabled&&c.enabled; return c;
}
inline void publishControlsStatus(const LiveControls& c) {
#ifndef GESTURE_TESTING
    wchar_t local[32768]{};
    if(!GetEnvironmentVariableW(L"LOCALAPPDATA",local,32768)) return;
    std::wstring dir=std::wstring(local)+L"\\PicoHandControl"; CreateDirectoryW(dir.c_str(),nullptr);
    auto target=dir+L"\\driver-status.ini",stage=target+L".tmp";
    std::wstring wide=L"[Driver]\nVersion=28\nProcessId="+std::to_wstring(GetCurrentProcessId())+
        L"\nAppliedRevision="+c.revision+L"\n";
    int n=WideCharToMultiByte(CP_UTF8,0,wide.data(),int(wide.size()),nullptr,0,nullptr,nullptr);
    std::string data(n,'\0'); WideCharToMultiByte(CP_UTF8,0,wide.data(),int(wide.size()),data.data(),n,nullptr,nullptr);
    HANDLE file=CreateFileW(stage.c_str(),GENERIC_WRITE,FILE_SHARE_READ,nullptr,CREATE_ALWAYS,FILE_ATTRIBUTE_NORMAL,nullptr);
    if(file==INVALID_HANDLE_VALUE) return;
    DWORD written=0; bool ok=WriteFile(file,data.data(),DWORD(data.size()),&written,nullptr)&&written==data.size(); CloseHandle(file);
    if(ok) MoveFileExW(stage.c_str(),target.c_str(),MOVEFILE_REPLACE_EXISTING);
#endif
}
