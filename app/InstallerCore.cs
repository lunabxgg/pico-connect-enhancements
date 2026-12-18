using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Runtime.InteropServices.ComTypes;
using System.Runtime.Serialization;
using System.Runtime.Serialization.Json;
using System.Security.Cryptography;
using System.Text;
using Microsoft.Win32;

[DataContract] sealed class SavedFile {
    [DataMember] public string RelativePath;
    [DataMember] public string Backup;
    [DataMember] public string OriginalHash;
    [DataMember] public string InstalledHash;
    [DataMember] public bool Existed;
}
[DataContract] sealed class InstallState {
    [DataMember] public int Schema=1;
    [DataMember] public string Version=Payload.AppVersion;
    [DataMember] public string PicoRoot;
    [DataMember] public string QualityRoot,QualityHash;
    [DataMember] public string InstalledUtc;
    [DataMember] public List<SavedFile> Files=new List<SavedFile>();
}
sealed class Compatibility {
    public string Root,Version,Summary;
    public byte[] OriginalDriver,OriginalSdk,PatchedDriver;
    // Verified: both components match the recorded hashes. Otherwise the build is unknown and
    // was recognised structurally; VrchatFix/DesktopModule say which parts can be installed.
    public bool Verified,VrchatFix,DesktopModule;
}
static class AppPaths {
    public const string Name="PICO 手势与手腕追踪增强";
    // Every published version carries AssemblyProduct "PICO Enhancements".
    public static bool IsOurApp(string file){try{return FileVersionInfo.GetVersionInfo(file).ProductName=="PICO Enhancements";}catch{return false;}}
    // The application icon (app/app.ico), shared by both windows.
    public static System.Drawing.Icon LoadIcon(){try{using(var s=Assembly.GetExecutingAssembly().GetManifestResourceStream("app.ico"))return s==null?null:new System.Drawing.Icon(s);}catch{return null;}}
    public static readonly string Home=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),"PICO Enhancements");
    public static readonly string Exe=Path.Combine(Home,"PicoEnhancements.exe");
    public static readonly string State=Path.Combine(Home,"installation.json");
    public static readonly string UserData=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"PicoHandControl");
    public static readonly string[] RelativeFiles={@"openvr_driver\bin\win64\driver_pico.dll",@"openvr_driver\bin\win64\driver_pico.codex-base.dll","ps_pico_connect_external_sdk.dll","ps_pico_connect_external_sdk.codex-base.dll"};
    public static string DriverDirectory(string root){return Path.Combine(root,@"openvr_driver\bin\win64");}
    public static string Canonical(string path){return Path.GetFullPath(path).TrimEnd(Path.DirectorySeparatorChar,Path.AltDirectorySeparatorChar);}
    public static string Within(string root,string relative){
        if(Path.IsPathRooted(relative))throw new IOException("安装记录中存在绝对路径。");
        string prefix=Canonical(root)+Path.DirectorySeparatorChar,full=Path.GetFullPath(Path.Combine(root,relative));
        if(!full.StartsWith(prefix,StringComparison.OrdinalIgnoreCase))throw new IOException("安装路径超出目标目录。");
        RejectLinks(full);return full;
    }
    public static void RejectLinks(string path){
        string current=Path.GetFullPath(path);
        while(!String.IsNullOrEmpty(current)){
            if((File.Exists(current)||Directory.Exists(current))&&(File.GetAttributes(current)&FileAttributes.ReparsePoint)!=0)throw new IOException("请使用实际安装目录，不支持符号链接或目录联接："+current);
            var parent=Path.GetDirectoryName(current);if(parent==current)break;current=parent;
        }
    }
}
static class Payload {
    public const string AppVersion="1.7.1",PicoVersion="20.6.7";
    // PICO Connect 20.6.7 (Streaming Service 2.5.6.7, build 104286354). Values from tools/locate_offsets.py.
    // This is the verified build. Other builds are handled without recorded values: see PeImage.
    public const string OriginalDriverHash="f636d9e64468c96e7f9073a53f90a1c2efeddca20f598e193dca6a77a5eb7c85";
    public const string PatchedDriverHash="da67c898076c8db2a6e8b2593f90b3d59d89a47a8ca289f455bac6ee0b7fff4b";
    public const string OriginalSdkHash="3b3f0192dfed6cf7b9a585fb093e1dad399dbe732c74f684f1013fd550a7cb60";
    // File offset of `setne bl` after the steam.app.438100 (VRChat) app-key search.
    const int VrchatPatchOffset=0x728f3;
    public static readonly byte[] Hand=Read("hand-module.dll"),Desktop=Read("desktop-module.dll");
    public static readonly string HandHash=Hash(Hand),DesktopHash=Hash(Desktop);
    // Published hand-module.dll: 1.3.2-1.3.4 (with pinch ray lock), 1.4.0-1.4.2 (input not routed on 20.6.7), 1.4.3-1.5.1.
    // Published desktop-module.dll: the last entry is 1.4.0-1.5.1. Later builds are also recognised by PeImage.IsOurProxy.
    public static readonly HashSet<string> KnownHand=new HashSet<string>(new[]{HandHash,"2df856e21bdc59111970f0b2d8e42c78f672ed2b718b3b405e8c2b860072988d","26de4176c4b23d30cb7ae145f9dd9690f7137b42cdc8131fc435f6bb25f20a4f","eae6567ca00902bed656e381ca388ff225f5ebb0dd7203c7b8658b970fac0ab6","e499efb207a316260bad5ab169e3054b11f5cb647d5b563122d5ba5f9a5c125f","1beaf6f8044d68946742bb0471743711c6279c50883c3cf849dd1bb1a56bed90","271399a1bed38ef0283e166a7972ef1a28bd52c0c07260bc84ef6c98a5997a5e"});
    public static readonly HashSet<string> KnownDesktop=new HashSet<string>(new[]{DesktopHash,"bfda230a0dcda2def9ba2d4a9333f63c79b2bfbf64ad442bad117eda0c6f2d91","519cd63694cc3dfe5dcf1198707886a100a3d793b02b5300b114cfefc6e96aa4","a8a292d509350b96c05d43b2304cd3c2059ca9283d78c0186af038188b7b6b23","f6e6acbf370e5219cecdd1f394d34ef033f0d3d76c3e51f679cd26c35fbce7b5","334ae38bae5480488dfe9e488c3dacb10c9bc22ec8750c6d127d12b59b3d76da","11f333cee35a85dd7253b91afcf6f2ce67fd50a1d886f61903d79968efdae499","e4f0093c6a0fe6cb11cd61bf5f4aa70ba1847eaac91b2d1187d2d90fa16062fd","355ab5002d57ddbb688f55089377c66c50a94e917f5cd314fe6e36bb9be5c0d3","77d4cb5a52e119f7db5447172210fadb6f71c42a62e3f8bf5fc444893ce8b758"});
    static byte[] Read(string name){using(var s=Assembly.GetExecutingAssembly().GetManifestResourceStream(name)){if(s==null)throw new IOException("缺少应用内置模块："+name);using(var m=new MemoryStream()){s.CopyTo(m);return m.ToArray();}}}
    public static string Hash(byte[] bytes){using(var h=SHA256.Create())return BitConverter.ToString(h.ComputeHash(bytes)).Replace("-","").ToLowerInvariant();}
    public static string FileHash(string path){return Hash(File.ReadAllBytes(path));}
    public static bool IsHand(byte[] data){return KnownHand.Contains(Hash(data))||PeImage.Parse(data)!=null&&PeImage.IsOurProxy(data);}
    public static bool IsDesktop(byte[] data){return KnownDesktop.Contains(Hash(data))||PeImage.Parse(data)!=null&&PeImage.IsOurProxy(data);}
    static byte[] Replace(byte[] data,int offset,byte[] bytes){var copy=(byte[])data.Clone();Buffer.BlockCopy(bytes,0,copy,offset,bytes.Length);return copy;}
    // Applies the VRChat interaction patch. On a build where the patch site cannot be
    // identified unambiguously the driver is returned unchanged and patched is false.
    public static byte[] PatchDriver(byte[] original,out bool patched){
        if(Hash(original)==OriginalDriverHash){
            var data=Replace(original,VrchatPatchOffset,PeImage.MovBl0Nop);
            if(Hash(data)!=PatchedDriverHash)throw new IOException("手势交互补丁校验失败。");patched=true;return data;
        }
        var sites=PeImage.VrchatSites(original,PeImage.SetneBl);
        patched=sites.Count==1&&PeImage.VrchatSites(original,PeImage.MovBl0Nop).Count==0;
        return patched?Replace(original,sites[0],PeImage.MovBl0Nop):original;
    }
    public static byte[] PatchDriver(byte[] original){bool patched;return PatchDriver(original,out patched);}
    // Undoes the patch on a driver this app patched; any other driver is returned as is.
    public static byte[] RecoverDriver(byte[] data){
        string hash=Hash(data);
        if(hash==OriginalDriverHash)return data;
        if(hash==PatchedDriverHash){
            data=Replace(data,VrchatPatchOffset,PeImage.SetneBl);
            if(Hash(data)!=OriginalDriverHash)throw new IOException("原始驱动恢复校验失败。");return data;
        }
        var sites=PeImage.VrchatSites(data,PeImage.MovBl0Nop);
        return sites.Count==1&&PeImage.VrchatSites(data,PeImage.SetneBl).Count==0?Replace(data,sites[0],PeImage.SetneBl):data;
    }
}
static class Detection {
    public static List<string> Candidates(){
        var list=new List<string>();
        try{var state=Installer.ReadState(AppPaths.State);if(state!=null)list.Add(state.PicoRoot);}catch{}
        foreach(string basePath in new[]{Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles),Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86)})
            foreach(string folder in new[]{"PICO Connect TMP","PICO Connect"})if(!String.IsNullOrEmpty(basePath))list.Add(Path.Combine(basePath,folder));
        foreach(var hive in new[]{RegistryHive.LocalMachine,RegistryHive.CurrentUser})foreach(var view in new[]{RegistryView.Registry64,RegistryView.Registry32}){
            try{using(var key=RegistryKey.OpenBaseKey(hive,view))using(var uninstall=key.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall")){
                if(uninstall==null)continue;foreach(string name in uninstall.GetSubKeyNames())using(var app=uninstall.OpenSubKey(name)){
                    if(app==null||Convert.ToString(app.GetValue("DisplayName")).IndexOf("PICO",StringComparison.OrdinalIgnoreCase)<0)continue;
                    var root=Convert.ToString(app.GetValue("InstallLocation"));if(!String.IsNullOrWhiteSpace(root))list.Add(root);
                }
            }}catch{}
        }
        return list.Where(x=>!String.IsNullOrWhiteSpace(x)&&Directory.Exists(x)).Select(AppPaths.Canonical).Distinct(StringComparer.OrdinalIgnoreCase).ToList();
    }
    // ownedStale: hashes of backing files this app wrote for an older PICO version
    // (from its install record); those may be replaced instead of refusing.
    public static Compatibility Inspect(string path,ICollection<string> ownedStale=null){
        if(String.IsNullOrWhiteSpace(path))throw new IOException("请选择 PICO 互联的安装目录。");
        string root=AppPaths.Canonical(path);AppPaths.RejectLinks(root);
        foreach(var relative in AppPaths.RelativeFiles)AppPaths.Within(root,relative);
        string driver=AppPaths.Within(root,AppPaths.RelativeFiles[0]),sdk=AppPaths.Within(root,AppPaths.RelativeFiles[2]);
        if(!File.Exists(driver)||!File.Exists(sdk))throw new IOException("这里不是完整的 PICO 互联安装目录。请选择包含 openvr_driver 的目录。");
        byte[] rawDriver=File.ReadAllBytes(driver),rawSdk=File.ReadAllBytes(sdk);
        if(Payload.IsHand(rawDriver)){string backing=AppPaths.Within(root,AppPaths.RelativeFiles[1]);if(!File.Exists(backing))throw new IOException("现有增强驱动缺少原始驱动备份。");rawDriver=File.ReadAllBytes(backing);}
        rawDriver=Payload.RecoverDriver(rawDriver);
        if(Payload.IsDesktop(rawSdk)){string backing=AppPaths.Within(root,AppPaths.RelativeFiles[3]);if(!File.Exists(backing))throw new IOException("现有码率模块缺少原始 SDK 备份。");rawSdk=File.ReadAllBytes(backing);}
        bool verified=Payload.Hash(rawDriver)==Payload.OriginalDriverHash&&Payload.Hash(rawSdk)==Payload.OriginalSdkHash;
        // An unknown build is accepted when both files are recognisably PICO's own components.
        if(!verified&&!PeImage.IsPicoDriver(rawDriver))throw new IOException("无法识别这里的 PICO 手势驱动（driver_pico.dll），未作修改。");
        if(!verified&&!PeImage.IsPicoSdk(rawSdk))throw new IOException("无法识别这里的 PICO 桌面串流 SDK，未作修改。");
        bool vrchat;byte[] patched=Payload.PatchDriver(rawDriver,out vrchat);bool desktop=verified||PeImage.SdkProxyable(rawSdk);
        // A backing file may be replaced when this app's record owns it or it is a PICO component this app kept there.
        for(int i=1;i<=3;i+=2){
            string file=AppPaths.Within(root,AppPaths.RelativeFiles[i]);if(!File.Exists(file))continue;byte[] content=File.ReadAllBytes(file);
            if(ownedStale!=null&&ownedStale.Contains(Payload.Hash(content)))continue;
            if(!(i==1?PeImage.IsPicoDriver(content):PeImage.IsPicoSdk(content)))throw new IOException("发现未知的原版备份，未覆盖："+AppPaths.RelativeFiles[i]);
        }
        string executable=new[]{"PICO Connect TMP.exe","PICO Connect.exe"}.Select(n=>Path.Combine(root,n)).FirstOrDefault(File.Exists);
        string version=executable==null?(verified?Payload.PicoVersion+"（组件校验匹配）":"未知版本"):FileVersionInfo.GetVersionInfo(executable).ProductVersion;
        string summary=verified?"兼容：手势驱动与桌面 SDK 均匹配已验证版本。":"兼容模式：这个版本的 PICO 互联还没有经过验证，已按文件结构自动适配。"
            +(vrchat?"":"VRChat 交互修复在此版本上不可用。")+(desktop?"":"桌面码率功能在此版本上不可用（SDK 接口有变化）。");
        return new Compatibility{Root=root,Version=version,OriginalDriver=rawDriver,OriginalSdk=rawSdk,PatchedDriver=patched,Verified=verified,VrchatFix=vrchat,DesktopModule=desktop,Summary=summary};
    }
    // Programs that hold the files being replaced.
    public static readonly string[] BusyNames={"vrserver","vrcompositor","VRChat","PICO Connect TMP","PICO Connect","PicoHandControl","PicoEnhancements"};
    public static List<Process> BusyProcesses(){
        var list=new List<Process>();int self=Process.GetCurrentProcess().Id;
        foreach(string name in BusyNames)foreach(var p in Process.GetProcessesByName(name)){if(p.Id!=self)list.Add(p);else p.Dispose();}
        return list;
    }
    public static string Busy(){
        var names=new List<string>();
        foreach(var p in BusyProcesses())using(p)names.Add(p.ProcessName);
        return String.Join("、",names.Distinct());
    }
}
sealed class FileTransaction : IDisposable {
    readonly List<Tuple<string,byte[]>> undo=new List<Tuple<string,byte[]>>();
    bool committed;
    public int FailAfter=-1;
    public void Write(string path,byte[] data){
        AppPaths.RejectLinks(path);var old=File.Exists(path)?File.ReadAllBytes(path):null;
        if(old!=null&&data!=null&&Payload.Hash(old)==Payload.Hash(data))return;
        undo.Add(Tuple.Create(path,old));Atomic(path,data);
        if(FailAfter>=0&&undo.Count>=FailAfter)throw new IOException("Simulated transaction failure");
    }
    public static void Atomic(string path,byte[] data){
        AppPaths.RejectLinks(path);Directory.CreateDirectory(Path.GetDirectoryName(path));
        string stage=path+".stage-"+Guid.NewGuid().ToString("N"),retired=path+".retired-"+Guid.NewGuid().ToString("N");
        if(data==null){
            if(!File.Exists(path))return;
            // A loaded DLL (e.g. inside the running streaming service) can be renamed but not
            // deleted; once renamed it is no longer found, and is removed at next reboot.
            File.Move(path,retired);
            try{File.Delete(retired);}catch(IOException){MoveFileEx(retired,null,4);}catch(UnauthorizedAccessException){MoveFileEx(retired,null,4);}
            return;
        }
        File.WriteAllBytes(stage,data);bool moved=false;
        try{if(File.Exists(path)){File.Move(path,retired);moved=true;}File.Move(stage,path);}
        catch{if(moved&&!File.Exists(path))File.Move(retired,path);throw;}
        finally{if(File.Exists(stage))File.Delete(stage);if(File.Exists(retired))try{File.Delete(retired);}catch(IOException){}catch(UnauthorizedAccessException){}}
    }
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)] static extern bool MoveFileEx(string existing,string replacement,int flags);
    public void Commit(){committed=true;}
    public void Dispose(){if(committed)return;var errors=new List<string>();for(int i=undo.Count-1;i>=0;i--)try{Atomic(undo[i].Item1,undo[i].Item2);}catch(Exception e){errors.Add(e.Message);}if(errors.Count>0)throw new IOException("回退未全部完成："+String.Join("; ",errors));}
}
sealed class Installer {
    public readonly string Home;
    public readonly bool Testing;
    public int FailAfter=-1;
    public string StatePath {get{return AppPaths.Within(Home,"installation.json");}}
    public Installer(string home,bool testing=false){Home=AppPaths.Canonical(home);Testing=testing;AppPaths.RejectLinks(Home);}
    public static InstallState ReadState(string path){if(!File.Exists(path))return null;using(var s=File.OpenRead(path))return (InstallState)new DataContractJsonSerializer(typeof(InstallState)).ReadObject(s);}
    static byte[] Serialize(InstallState state){using(var s=new MemoryStream()){new DataContractJsonSerializer(typeof(InstallState)).WriteObject(s,state);return s.ToArray();}}
    void ValidateState(InstallState state,bool allowRemoved=false){
        if(state==null||state.Schema!=1||state.Files==null||state.Files.Count!=4)throw new IOException("安装记录不完整。");
        AppPaths.RejectLinks(state.PicoRoot);
        var seen=new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach(var entry in state.Files){
            if(!AppPaths.RelativeFiles.Contains(entry.RelativePath)||!seen.Add(entry.RelativePath))throw new IOException("安装记录包含未知组件。");
            AppPaths.Within(state.PicoRoot,entry.RelativePath);
            if(entry.Existed){if(entry.Backup!="backups/driver.original"&&entry.Backup!="backups/sdk.original")throw new IOException("未知备份路径。");
                string backup=AppPaths.Within(Home,entry.Backup);if(!File.Exists(backup)||Payload.FileHash(backup)!=entry.OriginalHash)throw new IOException("原始文件备份校验失败。");
            }else if(entry.RelativePath!=AppPaths.RelativeFiles[1]&&entry.RelativePath!=AppPaths.RelativeFiles[3])throw new IOException("缺少原始 PICO 文件备份。");
        }
    }
    // Hashes of the backing files an install record says this app wrote.
    static HashSet<string> OwnedBacking(InstallState state){
        var owned=new HashSet<string>();
        if(state!=null&&state.Files!=null)foreach(var entry in state.Files)if(!entry.Existed&&entry.InstalledHash!=null)owned.Add(entry.InstalledHash);
        return owned;
    }
    static bool IsPico(string relative,byte[] data){return relative==AppPaths.RelativeFiles[0]?PeImage.IsPicoDriver(data):relative==AppPaths.RelativeFiles[2]&&PeImage.IsPicoSdk(data);}
    // True when the record belongs to an older PICO version and PICO's own update has
    // since replaced both recorded components with its newer originals.
    // The old backups are then obsolete and the record can be replaced without loss.
    public bool Superseded(InstallState state){
        if(state==null||state.Files==null||state.Files.Count!=4||String.IsNullOrEmpty(state.PicoRoot))return false;
        var driver=state.Files.FirstOrDefault(f=>f.RelativePath==AppPaths.RelativeFiles[0]);var sdk=state.Files.FirstOrDefault(f=>f.RelativePath==AppPaths.RelativeFiles[2]);
        if(driver==null||sdk==null)return false;
        string currentDriver=AppPaths.Within(state.PicoRoot,AppPaths.RelativeFiles[0]),currentSdk=AppPaths.Within(state.PicoRoot,AppPaths.RelativeFiles[2]);
        if(!File.Exists(currentDriver)||!File.Exists(currentSdk))return false;
        byte[] driverNow=File.ReadAllBytes(currentDriver),sdkNow=File.ReadAllBytes(currentSdk);
        if(!PeImage.IsPicoDriver(driverNow)||!PeImage.IsPicoSdk(sdkNow))return false;
        if(Payload.Hash(driverNow)==driver.OriginalHash&&Payload.Hash(sdkNow)==sdk.OriginalHash)return false;
        var owned=OwnedBacking(state);
        foreach(int i in new[]{1,3}){string file=AppPaths.Within(state.PicoRoot,AppPaths.RelativeFiles[i]);if(File.Exists(file)&&!owned.Contains(Payload.FileHash(file)))return false;}
        // Legacy quality files are never a reason to refuse: ours are removed, foreign ones left alone.
        return true;
    }
    public InstallState Install(string root,Action<string> progress){
        if(!Testing){string busy=Detection.Busy();if(busy!="")throw new IOException("请先退出以下程序，然后再次点击安装："+busy+"。PICO 互联需要从托盘完全退出。");}
        var previous=ReadState(StatePath);
        progress("校验 PICO 组件…");var compatible=Detection.Inspect(root,OwnedBacking(previous));
        if(compatible.Root.StartsWith(Home+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)||Home.StartsWith(compatible.Root+Path.DirectorySeparatorChar,StringComparison.OrdinalIgnoreCase)||String.Equals(Home,compatible.Root,StringComparison.OrdinalIgnoreCase))throw new IOException("应用目录与 PICO 目录不能重叠。");
        bool superseded=false;
        if(previous!=null){
            if(!String.Equals(AppPaths.Canonical(previous.PicoRoot),compatible.Root,StringComparison.OrdinalIgnoreCase))throw new IOException("已安装到另一个 PICO 目录，请先卸载现有增强组件。");
            superseded=Superseded(previous);
            if(superseded)progress("检测到 PICO 已更新并恢复原版文件，替换旧版本安装记录…");else ValidateState(previous,true);
        }
        byte[] self=Testing?Encoding.UTF8.GetBytes("test-application"):File.ReadAllBytes(Assembly.GetExecutingAssembly().Location);
        string appFile=AppPaths.Within(Home,"PicoEnhancements.exe");
        if(previous==null&&File.Exists(appFile)&&Payload.FileHash(appFile)!=Payload.Hash(self)){
            // A copy of this app whose record is gone (e.g. uninstalled from the downloaded exe) is replaced; anything else is left alone.
            if(!AppPaths.IsOurApp(appFile))throw new IOException("应用目录中已有未登记的程序，已停止安装。请先检查 PICO Enhancements 目录。");
            progress("发现上次卸载后留下的旧版程序，将一并替换。");
        }
        var state=previous==null||superseded?new InstallState{PicoRoot=compatible.Root}:previous;state.InstalledUtc=DateTime.UtcNow.ToString("o");state.Version=Payload.AppVersion;
        if(!compatible.Verified)progress(compatible.Summary);
        // Without the desktop module the SDK stays PICO's own file and gets no backing copy.
        byte[][] contents={Payload.Hand,compatible.PatchedDriver,compatible.DesktopModule?Payload.Desktop:compatible.OriginalSdk,compatible.DesktopModule?compatible.OriginalSdk:null};
        var originals=new[]{compatible.OriginalDriver,null,compatible.OriginalSdk,null};
        // The record always describes the originals found now: a PICO update may have replaced either component since the last install.
        state.Files=new List<SavedFile>();
        for(int i=0;i<4;i++)state.Files.Add(new SavedFile{RelativePath=AppPaths.RelativeFiles[i],Existed=originals[i]!=null,Backup=i==0?"backups/driver.original":i==2?"backups/sdk.original":null,OriginalHash=originals[i]==null?null:Payload.Hash(originals[i]),InstalledHash=contents[i]==null?null:Payload.Hash(contents[i])});
        using(var transaction=new FileTransaction{FailAfter=FailAfter}){
            progress("保存原始文件备份…");
            transaction.Write(AppPaths.Within(Home,"backups/driver.original"),compatible.OriginalDriver);
            transaction.Write(AppPaths.Within(Home,"backups/sdk.original"),compatible.OriginalSdk);
            // Backing files are installed before either proxy can be loaded.
            foreach(int i in new[]{1,3,0,2})transaction.Write(AppPaths.Within(compatible.Root,AppPaths.RelativeFiles[i]),contents[i]);
            string config=AppPaths.Within(compatible.Root,@"openvr_driver\bin\win64\codex-controls.ini");
            if(!File.Exists(config)){
                var text=new StringBuilder("; PICO Enhancements settings\r\n");
                foreach(var group in Profile.Defaults.GroupBy(x=>x.Key.Split('/')[0])){text.Append('[').Append(group.Key).Append("]\r\n");foreach(var kv in group)text.Append(kv.Key.Substring(kv.Key.IndexOf('/')+1)).Append('=').Append(kv.Value).Append("\r\n");}
                transaction.Write(config,Encoding.UTF8.GetBytes(text.ToString()));
            }
            // 1.4.0 no longer ships the desktop quality module; remove what an older version left.
            if(LegacyQuality.Remove(transaction,previous,Testing)>0)progress("已移除旧版静止画质模块。");
            state.QualityRoot=null;state.QualityHash=null;
            progress("安装控制面板…");transaction.Write(AppPaths.Within(Home,"PicoEnhancements.exe"),self);
            transaction.Write(StatePath,Serialize(state));
            foreach(var entry in state.Files){
                string file=AppPaths.Within(state.PicoRoot,entry.RelativePath);
                if(entry.InstalledHash==null?File.Exists(file):!File.Exists(file)||Payload.FileHash(file)!=entry.InstalledHash)throw new IOException("安装后校验失败。");
            }
            transaction.Commit();
        }
        if(!Testing){try{Integration.Register(Home);}catch(Exception e){progress("组件已安装；快捷方式注册失败，可从安装目录启动："+e.Message);}}
        progress("安装完成。请重新启动 PICO 互联和 SteamVR，然后打开控制面板。");return state;
    }
    public void Uninstall(Action<string> progress){
        if(!Testing){string busy=Detection.Busy();if(busy!="")throw new IOException("请先退出以下程序："+busy);}
        var state=ReadState(StatePath);
        if(Superseded(state)){
            // PICO's update already restored its own (newer) originals; only remove what this app still owns.
            var owned=OwnedBacking(state);
            using(var transaction=new FileTransaction{FailAfter=FailAfter}){
                foreach(int i in new[]{1,3}){string file=AppPaths.Within(state.PicoRoot,AppPaths.RelativeFiles[i]);if(File.Exists(file)&&owned.Contains(Payload.FileHash(file)))transaction.Write(file,null);}
                LegacyQuality.Remove(transaction,state,Testing);
                transaction.Write(StatePath,null);transaction.Commit();
            }
            if(!Testing)try{Integration.Unregister(Home);}catch(Exception e){progress("旧安装记录已清除；部分快捷方式需要手动删除："+e.Message);}
            progress("PICO 更新时已恢复原版文件；旧版本增强组件记录已清除。手势与码率设置已保留。");return;
        }
        ValidateState(state,true);
        var replacedByPico=new HashSet<string>();
        foreach(var entry in state.Files){
            string target=AppPaths.Within(state.PicoRoot,entry.RelativePath);
            if(File.Exists(target)&&Payload.FileHash(target)==entry.InstalledHash)continue;
            // Already back to the recorded original (e.g. PICO repaired itself).
            if(entry.Existed?File.Exists(target)&&Payload.FileHash(target)==entry.OriginalHash:!File.Exists(target))continue;
            // A PICO update replaced this component with a newer original: keep PICO's file.
            if(entry.Existed&&File.Exists(target)&&IsPico(entry.RelativePath,File.ReadAllBytes(target))){replacedByPico.Add(entry.RelativePath);continue;}
            throw new IOException("PICO 文件在安装后发生变化。为保留当前版本，已停止卸载："+entry.RelativePath);
        }
        progress("恢复原版 PICO 组件…");
        using(var transaction=new FileTransaction{FailAfter=FailAfter}){
            foreach(var entry in state.Files.OrderByDescending(e=>e.Existed))if(!replacedByPico.Contains(entry.RelativePath))transaction.Write(AppPaths.Within(state.PicoRoot,entry.RelativePath),entry.Existed?File.ReadAllBytes(AppPaths.Within(Home,entry.Backup)):null);
            LegacyQuality.Remove(transaction,state,Testing);
            transaction.Write(StatePath,null);transaction.Commit();
        }
        if(!Testing)try{Integration.Unregister(Home);}catch(Exception e){progress("原版组件已恢复；部分快捷方式需要手动删除："+e.Message);}
        progress("增强组件已卸载，原版 PICO 文件已恢复。手势与码率设置已保留，便于以后重装。");
    }
}
static class Integration {
    const string Key=@"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\PicoEnhancements";
    public static string Menu {get{return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonPrograms),"PICO Enhancements");}}
    // IShellLinkW/IPersistFile are Unicode end to end. WScript.Shell converts the
    // .lnk path through the ANSI code page, so Chinese names fail on non-Chinese locales.
    [ComImport,Guid("00021401-0000-0000-C000-000000000046")] class ShellLinkObject {}
    [ComImport,InterfaceType(ComInterfaceType.InterfaceIsIUnknown),Guid("000214F9-0000-0000-C000-000000000046")]
    interface IShellLinkW {
        void GetPath([Out,MarshalAs(UnmanagedType.LPWStr)] StringBuilder file,int max,IntPtr findData,uint flags);
        void GetIDList(out IntPtr idl);void SetIDList(IntPtr idl);
        void GetDescription([Out,MarshalAs(UnmanagedType.LPWStr)] StringBuilder name,int max);
        void SetDescription([MarshalAs(UnmanagedType.LPWStr)] string name);
        void GetWorkingDirectory([Out,MarshalAs(UnmanagedType.LPWStr)] StringBuilder dir,int max);
        void SetWorkingDirectory([MarshalAs(UnmanagedType.LPWStr)] string dir);
        void GetArguments([Out,MarshalAs(UnmanagedType.LPWStr)] StringBuilder args,int max);
        void SetArguments([MarshalAs(UnmanagedType.LPWStr)] string args);
        void GetHotkey(out short key);void SetHotkey(short key);
        void GetShowCmd(out int cmd);void SetShowCmd(int cmd);
        void GetIconLocation([Out,MarshalAs(UnmanagedType.LPWStr)] StringBuilder path,int max,out int icon);
        void SetIconLocation([MarshalAs(UnmanagedType.LPWStr)] string path,int icon);
        void SetRelativePath([MarshalAs(UnmanagedType.LPWStr)] string path,uint reserved);
        void Resolve(IntPtr hwnd,uint flags);
        void SetPath([MarshalAs(UnmanagedType.LPWStr)] string file);
    }
    public static void Shortcut(string path,string exe,string args){
        Directory.CreateDirectory(Path.GetDirectoryName(path));
        var link=(IShellLinkW)new ShellLinkObject();
        try{
            link.SetPath(exe);link.SetArguments(args);link.SetWorkingDirectory(Path.GetDirectoryName(exe));link.SetDescription(AppPaths.Name);link.SetIconLocation(exe,0);
            ((IPersistFile)link).Save(path,true);
        }finally{Marshal.ReleaseComObject(link);}
    }
    public static void Register(string home){
        string exe=AppPaths.Within(home,"PicoEnhancements.exe");
        using(var key=Registry.LocalMachine.CreateSubKey(Key)){
            key.SetValue("DisplayName",AppPaths.Name);key.SetValue("DisplayVersion",Payload.AppVersion);key.SetValue("Publisher","Community build");key.SetValue("InstallLocation",home);
            key.SetValue("DisplayIcon",exe);key.SetValue("UninstallString","\""+exe+"\" --uninstall");key.SetValue("NoModify",1,RegistryValueKind.DWord);
        }
        Shortcut(Path.Combine(Menu,"PICO 控制面板.lnk"),exe,"");Shortcut(Path.Combine(Menu,"安装管理与卸载.lnk"),exe,"--manage");
        Shortcut(Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonDesktopDirectory),"PICO 增强控制面板.lnk"),exe,"");
    }
    public static void Unregister(string home){
        string desktop=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.CommonDesktopDirectory),"PICO 增强控制面板.lnk");
        foreach(var file in new[]{desktop,Path.Combine(Menu,"PICO 控制面板.lnk"),Path.Combine(Menu,"安装管理与卸载.lnk")})if(File.Exists(file))File.Delete(file);
        if(Directory.Exists(Menu)&&!Directory.EnumerateFileSystemEntries(Menu).Any())Directory.Delete(Menu);
        using(var key=Registry.LocalMachine.OpenSubKey(Key))if(key!=null&&String.Equals(Convert.ToString(key.GetValue("InstallLocation")),home,StringComparison.OrdinalIgnoreCase))Registry.LocalMachine.DeleteSubKeyTree(Key,false);
    }
}
