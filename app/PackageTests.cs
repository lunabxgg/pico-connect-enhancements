using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.Serialization.Json;
using System.Text;

static class PackageTests {
    static int checks;
    static void Check(bool condition,string message){checks++;if(!condition)throw new Exception("TEST FAILED: "+message);}
    static void Reject(Action action,string message){bool failed=false;try{action();}catch(IOException){failed=true;}Check(failed,message);}
    static string Fixture(string parent,string name,byte[] driver,byte[] sdk){
        string root=Path.Combine(parent,name);Directory.CreateDirectory(AppPaths.DriverDirectory(root));
        File.WriteAllBytes(AppPaths.Within(root,AppPaths.RelativeFiles[0]),driver);File.WriteAllBytes(AppPaths.Within(root,AppPaths.RelativeFiles[2]),sdk);return root;
    }
    public static int Run(string driverFile,string sdkFile,string output,string previousApp=null){
        Directory.CreateDirectory(output);string run=Path.Combine(output,"package-check-"+Guid.NewGuid().ToString("N"));Directory.CreateDirectory(run);
        try{
            byte[] original=File.ReadAllBytes(driverFile),sdk=File.ReadAllBytes(sdkFile);
            Check(Payload.Hash(original)==Payload.OriginalDriverHash,"real pristine driver fixture");Check(Payload.Hash(sdk)==Payload.OriginalSdkHash,"real pristine SDK fixture");
            Check(PeImage.Parse(Payload.Hand).Exports().Contains(PeImage.DriverExport),"embedded hand proxy exports exact HmdDriverFactory symbol");
            Check(PeImage.Parse(Payload.Desktop).Exports().SequenceEqual(new[]{PeImage.SdkExport}),"embedded desktop proxy exports exact unquoted PICO SDK Create symbol");
            Check(Payload.Hash(Payload.PatchDriver(original))==Payload.PatchedDriverHash,"VRChat patch matches verified build");
            Check(Payload.Hash(Payload.RecoverDriver(Payload.PatchDriver(original)))==Payload.OriginalDriverHash,"recover pristine original");
            string root=Fixture(run,"PICO 测试目录 with spaces",original,sdk),home=Path.Combine(run,"独立应用");var engine=new Installer(home,true);
            Check(Detection.Inspect(root).Root==AppPaths.Canonical(root),"Unicode/space install path supported");
            var state=engine.Install(root,s=>{});
            Check(Payload.FileHash(AppPaths.Within(root,AppPaths.RelativeFiles[0]))==Payload.HandHash,"hand payload installed");
            Check(Payload.FileHash(AppPaths.Within(root,AppPaths.RelativeFiles[1]))==Payload.PatchedDriverHash,"interactive backing generated locally");
            Check(Payload.FileHash(AppPaths.Within(root,AppPaths.RelativeFiles[2]))==Payload.DesktopHash,"desktop payload installed");
            Check(Payload.FileHash(AppPaths.Within(root,AppPaths.RelativeFiles[3]))==Payload.OriginalSdkHash,"SDK backup generated locally");
            string config=Path.Combine(AppPaths.DriverDirectory(root),"codex-controls.ini");var values=Profile.Read(config);
            Check(values["DesktopStream/Enabled"]=="0"&&values["Controls/Enabled"]=="1"&&values["WristBridge/Enabled"]=="1"&&!values.Keys.Any(k=>Profile.Obsolete.Any(o=>k.StartsWith(o))),"fresh defaults contain wrist fusion and core features without obsolete keys");
            values["Controls/LeftHoldMs"]="1300";values["DesktopStream/TargetMbps"]="275";values["Future/Keep"]="yes";Profile.Save(AppPaths.DriverDirectory(root),values);
            string configHash=Payload.FileHash(config),backupHash=Payload.FileHash(Path.Combine(home,"backups","driver.original"));engine.Install(root,s=>{});
            Check(Payload.FileHash(config)==configHash,"repair preserves entire config byte-for-byte");
            Check(Payload.FileHash(Path.Combine(home,"backups","driver.original"))==backupHash,"repair preserves pristine backup");
            string other=Fixture(run,"other install",original,sdk);Reject(()=>engine.Install(other,s=>{}),"cannot silently move existing installation");
            Reject(()=>AppPaths.Within(root,@"..\outside.dll"),"path traversal rejected");
            Reject(()=>AppPaths.Within(root,Path.GetFullPath(driverFile)),"absolute relative-path rejected");
            string targetSdk=AppPaths.Within(root,AppPaths.RelativeFiles[2]);byte[] modified=(byte[])Payload.Desktop.Clone();modified[modified.Length-1]^=1;File.WriteAllBytes(targetSdk,modified);
            Reject(()=>engine.Uninstall(s=>{}),"uninstall refuses a changed PICO component");
            Check(Payload.FileHash(AppPaths.Within(root,AppPaths.RelativeFiles[0]))==Payload.HandHash,"refused uninstall leaves other component untouched");File.WriteAllBytes(targetSdk,Payload.Desktop);
            string sdkBackup=Path.Combine(home,"backups","sdk.original");File.WriteAllBytes(sdkBackup,new byte[]{1,2,3});Reject(()=>engine.Uninstall(s=>{}),"corrupt backup blocks restoration");File.WriteAllBytes(sdkBackup,sdk);
            engine.FailAfter=2;Reject(()=>engine.Uninstall(s=>{}),"uninstall failure triggers rollback");engine.FailAfter=-1;
            Check(Payload.FileHash(targetSdk)==Payload.DesktopHash&&Payload.FileHash(AppPaths.Within(root,AppPaths.RelativeFiles[0]))==Payload.HandHash&&File.Exists(engine.StatePath),"uninstall rollback restores installed pair and state");
            engine.Uninstall(s=>{});
            Check(Payload.FileHash(AppPaths.Within(root,AppPaths.RelativeFiles[0]))==Payload.OriginalDriverHash,"uninstall restores pristine driver");
            Check(Payload.FileHash(targetSdk)==Payload.OriginalSdkHash,"uninstall restores pristine SDK");
            Check(!File.Exists(AppPaths.Within(root,AppPaths.RelativeFiles[1]))&&!File.Exists(AppPaths.Within(root,AppPaths.RelativeFiles[3]))&&!File.Exists(engine.StatePath),"uninstall removes backing modules and record");
            Check(Payload.FileHash(config)==configHash,"uninstall preserves personal enhancement preferences");
            string failRoot=Fixture(run,"rollback fixture",original,sdk),failHome=Path.Combine(run,"rollback app");var fail=new Installer(failHome,true){FailAfter=3};Reject(()=>fail.Install(failRoot,s=>{}),"install failure triggers rollback");
            Check(Payload.FileHash(AppPaths.Within(failRoot,AppPaths.RelativeFiles[0]))==Payload.OriginalDriverHash&&Payload.FileHash(AppPaths.Within(failRoot,AppPaths.RelativeFiles[2]))==Payload.OriginalSdkHash,"failed install leaves originals intact");
            Check(!File.Exists(AppPaths.Within(failRoot,AppPaths.RelativeFiles[1]))&&!File.Exists(fail.StatePath),"failed install removes partial backing/state");
            string collisionRoot=Fixture(run,"collision fixture",original,sdk),collisionHome=Path.Combine(run,"collision app");Directory.CreateDirectory(collisionHome);
            string collisionExe=Path.Combine(collisionHome,"PicoEnhancements.exe");File.WriteAllText(collisionExe,"unrelated application");
            Reject(()=>new Installer(collisionHome,true).Install(collisionRoot,s=>{}),"unknown application collision rejected");
            {
                // Uninstalled from the downloaded copy: record gone, an older copy of this app left in the app folder.
                string leftoverRoot=Fixture(run,"leftover fixture",original,sdk),leftoverHome=Path.Combine(run,"leftover app");Directory.CreateDirectory(leftoverHome);
                string leftoverExe=Path.Combine(leftoverHome,"PicoEnhancements.exe");File.Copy(previousApp??Assembly.GetExecutingAssembly().Location,leftoverExe);
                var messages=new List<string>();var leftover=new Installer(leftoverHome,true);leftover.Install(leftoverRoot,messages.Add);
                Check(messages.Any(m=>m.Contains("旧版程序"))&&File.ReadAllText(leftoverExe)=="test-application"&&Payload.FileHash(AppPaths.Within(leftoverRoot,AppPaths.RelativeFiles[0]))==Payload.HandHash,"leftover copy of this app (no record) is replaced on install");
                leftover.Uninstall(s=>{});
            }
            Check(File.ReadAllText(collisionExe)=="unrelated application"&&Payload.FileHash(AppPaths.Within(collisionRoot,AppPaths.RelativeFiles[0]))==Payload.OriginalDriverHash&&!File.Exists(AppPaths.Within(collisionRoot,AppPaths.RelativeFiles[1])),"collision rejection leaves application and PICO untouched");
            // Files that are not PICO components are refused before any write.
            byte[] bad=Encoding.UTF8.GetBytes("not a PICO driver");string badRoot=Fixture(run,"unrecognised files",bad,sdk);
            Reject(()=>new Installer(Path.Combine(run,"bad app"),true).Install(badRoot,s=>{}),"unrecognised driver rejected before writes");Check(Payload.FileHash(AppPaths.Within(badRoot,AppPaths.RelativeFiles[0]))==Payload.Hash(bad),"unrecognised driver untouched");
            string badSdkRoot=Fixture(run,"unrecognised sdk",original,Payload.Hand);
            Reject(()=>new Installer(Path.Combine(run,"bad sdk app"),true).Install(badSdkRoot,s=>{}),"unrecognised SDK rejected before writes");Check(Payload.FileHash(AppPaths.Within(badSdkRoot,AppPaths.RelativeFiles[0]))==Payload.OriginalDriverHash,"unrecognised SDK: driver untouched");
            {
                // A PICO build without recorded hashes: same structure, different bytes.
                byte[] patchedKnown=Payload.PatchDriver(original);int knownSite=Enumerable.Range(0,original.Length).First(i=>original[i]!=patchedKnown[i]);
                Check(PeImage.VrchatSites(original,PeImage.SetneBl).SequenceEqual(new[]{knownSite})&&PeImage.VrchatSites(original,PeImage.MovBl0Nop).Count==0,"structural search finds exactly the verified VRChat patch site");
                Check(PeImage.VrchatSites(patchedKnown,PeImage.MovBl0Nop).SequenceEqual(new[]{knownSite})&&PeImage.VrchatSites(patchedKnown,PeImage.SetneBl).Count==0,"patched site recognised on the patched driver");
                Check(PeImage.IsPicoDriver(original)&&PeImage.IsPicoDriver(patchedKnown)&&PeImage.IsPicoSdk(sdk)&&PeImage.SdkProxyable(sdk),"PICO components recognised structurally");
                Check(!PeImage.IsPicoDriver(Payload.Hand)&&!PeImage.IsPicoSdk(Payload.Desktop)&&!PeImage.IsPicoDriver(sdk)&&!PeImage.IsPicoSdk(original)&&Payload.IsHand(Payload.Hand)&&Payload.IsDesktop(Payload.Desktop)&&!Payload.IsHand(original)&&!Payload.IsDesktop(sdk),"this app's modules are never mistaken for PICO components");
                byte[] newDriver=(byte[])original.Clone(),newSdk=(byte[])sdk.Clone();newDriver[100]^=1;newSdk[100]^=1;
                byte[] newPatched=(byte[])newDriver.Clone();Buffer.BlockCopy(PeImage.MovBl0Nop,0,newPatched,knownSite,3);
                bool didPatch;Check(Payload.Hash(Payload.PatchDriver(newDriver,out didPatch))==Payload.Hash(newPatched)&&didPatch&&Payload.Hash(Payload.RecoverDriver(newPatched))==Payload.Hash(newDriver),"unverified driver patched and recovered at the located site");
                string newRoot=Fixture(run,"unverified PICO build",newDriver,newSdk),newHome=Path.Combine(run,"unverified app");var compat=new Installer(newHome,true);
                var seen=Detection.Inspect(newRoot);Check(!seen.Verified&&seen.VrchatFix&&seen.DesktopModule&&seen.Summary.Contains("兼容模式"),"unverified build accepted in compatibility mode");
                var notes=new List<string>();compat.Install(newRoot,notes.Add);
                Check(notes.Any(n=>n.Contains("兼容模式"))&&Payload.FileHash(AppPaths.Within(newRoot,AppPaths.RelativeFiles[0]))==Payload.HandHash&&Payload.FileHash(AppPaths.Within(newRoot,AppPaths.RelativeFiles[1]))==Payload.Hash(newPatched)&&Payload.FileHash(AppPaths.Within(newRoot,AppPaths.RelativeFiles[2]))==Payload.DesktopHash&&Payload.FileHash(AppPaths.Within(newRoot,AppPaths.RelativeFiles[3]))==Payload.Hash(newSdk),"unverified build: both modules installed over its own originals");
                Check(Payload.FileHash(Path.Combine(newHome,"backups","driver.original"))==Payload.Hash(newDriver)&&Payload.FileHash(Path.Combine(newHome,"backups","sdk.original"))==Payload.Hash(newSdk),"unverified build: exact originals backed up");
                compat.Install(newRoot,s=>{});Check(Detection.Inspect(newRoot).OriginalDriver.SequenceEqual(newDriver),"repair on an unverified build sees through this app's modules");
                compat.Uninstall(s=>{});
                Check(Payload.FileHash(AppPaths.Within(newRoot,AppPaths.RelativeFiles[0]))==Payload.Hash(newDriver)&&Payload.FileHash(AppPaths.Within(newRoot,AppPaths.RelativeFiles[2]))==Payload.Hash(newSdk)&&!File.Exists(AppPaths.Within(newRoot,AppPaths.RelativeFiles[1]))&&!File.Exists(AppPaths.Within(newRoot,AppPaths.RelativeFiles[3]))&&!File.Exists(compat.StatePath),"unverified build: uninstall restores its originals byte for byte");
                // PICO updates over an installed copy: both components become newer originals, backing files stay behind.
                string updRoot=Fixture(run,"PICO updated in place",original,sdk),updHome=Path.Combine(run,"updated app");var upd=new Installer(updHome,true);upd.Install(updRoot,s=>{});
                File.WriteAllBytes(AppPaths.Within(updRoot,AppPaths.RelativeFiles[0]),newDriver);File.WriteAllBytes(AppPaths.Within(updRoot,AppPaths.RelativeFiles[2]),newSdk);
                Check(upd.Superseded(Installer.ReadState(upd.StatePath)),"record superseded by an update to an unverified build");
                var after=upd.Install(updRoot,s=>{});
                Check(after.Files.Single(f=>f.RelativePath==AppPaths.RelativeFiles[0]).OriginalHash==Payload.Hash(newDriver)&&Payload.FileHash(AppPaths.Within(updRoot,AppPaths.RelativeFiles[1]))==Payload.Hash(newPatched)&&Payload.FileHash(AppPaths.Within(updRoot,AppPaths.RelativeFiles[3]))==Payload.Hash(newSdk)&&Payload.FileHash(AppPaths.Within(updRoot,AppPaths.RelativeFiles[0]))==Payload.HandHash,"reinstall after a PICO update adopts the new originals");
                // PICO then replaces only the driver: uninstall keeps PICO's newer driver and restores the SDK.
                byte[] newerDriver=(byte[])newDriver.Clone();newerDriver[101]^=1;File.WriteAllBytes(AppPaths.Within(updRoot,AppPaths.RelativeFiles[0]),newerDriver);
                Check(!upd.Superseded(Installer.ReadState(upd.StatePath)),"record not superseded while the SDK is still this app's module");
                upd.Install(updRoot,s=>{});
                Check(Payload.FileHash(Path.Combine(updHome,"backups","driver.original"))==Payload.Hash(newerDriver)&&Installer.ReadState(upd.StatePath).Files.Single(f=>f.RelativePath==AppPaths.RelativeFiles[0]).OriginalHash==Payload.Hash(newerDriver),"repair after a driver-only update records the newer driver");
                File.WriteAllBytes(AppPaths.Within(updRoot,AppPaths.RelativeFiles[0]),newDriver);upd.Uninstall(s=>{});
                Check(Payload.FileHash(AppPaths.Within(updRoot,AppPaths.RelativeFiles[0]))==Payload.Hash(newDriver)&&Payload.FileHash(AppPaths.Within(updRoot,AppPaths.RelativeFiles[2]))==Payload.Hash(newSdk)&&!File.Exists(AppPaths.Within(updRoot,AppPaths.RelativeFiles[1]))&&!File.Exists(AppPaths.Within(updRoot,AppPaths.RelativeFiles[3]))&&!File.Exists(upd.StatePath),"uninstall keeps a driver PICO replaced and restores the SDK");
                // The SDK's Create signature changed: the proxy could not be loaded, so the SDK is left alone.
                byte[] oddSdk=(byte[])sdk.Clone();int nameAt=Enumerable.Range(0,oddSdk.Length-PeImage.SdkExport.Length).First(i=>Encoding.ASCII.GetString(oddSdk,i,PeImage.SdkExport.Length)==PeImage.SdkExport);oddSdk[nameAt+PeImage.SdkExport.Length-1]=(byte)'X';
                Check(PeImage.IsPicoSdk(oddSdk)&&!PeImage.SdkProxyable(oddSdk),"changed SDK export recognised as PICO's but not proxyable");
                string oddRoot=Fixture(run,"changed SDK interface",newDriver,oddSdk);var odd=new Installer(Path.Combine(run,"changed sdk app"),true);
                var oddSeen=Detection.Inspect(oddRoot);Check(!oddSeen.DesktopModule&&oddSeen.Summary.Contains("桌面码率"),"changed SDK interface reported");
                odd.Install(oddRoot,s=>{});
                Check(Payload.FileHash(AppPaths.Within(oddRoot,AppPaths.RelativeFiles[0]))==Payload.HandHash&&Payload.FileHash(AppPaths.Within(oddRoot,AppPaths.RelativeFiles[2]))==Payload.Hash(oddSdk)&&!File.Exists(AppPaths.Within(oddRoot,AppPaths.RelativeFiles[3])),"changed SDK interface: gestures installed, SDK untouched");
                odd.Install(oddRoot,s=>{});odd.Uninstall(s=>{});
                Check(Payload.FileHash(AppPaths.Within(oddRoot,AppPaths.RelativeFiles[0]))==Payload.Hash(newDriver)&&Payload.FileHash(AppPaths.Within(oddRoot,AppPaths.RelativeFiles[2]))==Payload.Hash(oddSdk)&&!File.Exists(odd.StatePath),"changed SDK interface: uninstall restores the driver");
                // A driver where the patch site cannot be found is installed without the VRChat fix.
                byte[] noSite=(byte[])newDriver.Clone();noSite[knownSite+2]=0xc1;
                var plain=Detection.Inspect(Fixture(run,"no patch site",noSite,newSdk));
                Check(!plain.VrchatFix&&plain.PatchedDriver.SequenceEqual(noSite)&&plain.Summary.Contains("VRChat"),"missing patch site: driver kept unpatched and reported");
            }
            string migrated=Fixture(run,"existing enhancements",Payload.Hand,Payload.Desktop);File.WriteAllBytes(AppPaths.Within(migrated,AppPaths.RelativeFiles[1]),Payload.PatchDriver(original));File.WriteAllBytes(AppPaths.Within(migrated,AppPaths.RelativeFiles[3]),sdk);
            var migration=new Installer(Path.Combine(run,"migration app"),true);migration.Install(migrated,s=>{});migration.Uninstall(s=>{});
            Check(Payload.FileHash(AppPaths.Within(migrated,AppPaths.RelativeFiles[0]))==Payload.OriginalDriverHash&&Payload.FileHash(AppPaths.Within(migrated,AppPaths.RelativeFiles[2]))==Payload.OriginalSdkHash,"legacy deployment migrates and restores pristine originals");
            if(previousApp!=null){
                // A published release (1.3.4 or 1.4.0): its real module bytes, upgraded in place.
                var previousAssembly=Assembly.LoadFile(Path.GetFullPath(previousApp));
                Func<string,byte[]> resource=name=>{using(var stream=previousAssembly.GetManifestResourceStream(name)){if(stream==null)return null;using(var buffer=new MemoryStream()){stream.CopyTo(buffer);return buffer.ToArray();}}};
                byte[] oldHand=resource("hand-module.dll"),oldDesktop=resource("desktop-module.dll"),oldQuality=resource("quality-module.dll")??Encoding.UTF8.GetBytes("no quality module in this release");
                // An app-only release (e.g. 1.4.3 -> 1.5.0) ships the same hand module: recognized, kept as is.
                Check(Payload.KnownHand.Contains(Payload.Hash(oldHand)),"published previous hand module recognized as ours");
                Check(Payload.KnownDesktop.Contains(Payload.Hash(oldDesktop)),"published previous desktop module recognized as ours");
                string upgradeRoot=Fixture(run,"upgrade from published 1.3.4",original,sdk),upgradeHome=Path.Combine(run,"upgrade app"),upgradeService=Path.Combine(run,"upgrade service");Directory.CreateDirectory(upgradeService);
                var upgrade=new Installer(upgradeHome,true);var oldState=upgrade.Install(upgradeRoot,s=>{});
                File.WriteAllBytes(AppPaths.Within(upgradeRoot,AppPaths.RelativeFiles[0]),oldHand);File.WriteAllBytes(AppPaths.Within(upgradeRoot,AppPaths.RelativeFiles[2]),oldDesktop);
                File.WriteAllBytes(Path.Combine(upgradeService,LegacyQuality.DllName),oldQuality);File.WriteAllBytes(Path.Combine(upgradeService,LegacyQuality.MapName),LegacyQuality.Mapping(upgradeRoot));
                File.WriteAllText(Path.Combine(upgradeService,"PICO Streaming Service.exe"),"service stays");
                oldState.Version="1.3.4";oldState.QualityRoot=upgradeService;oldState.QualityHash=Payload.Hash(oldQuality);
                oldState.Files.Single(f=>f.RelativePath==AppPaths.RelativeFiles[0]).InstalledHash=Payload.Hash(oldHand);oldState.Files.Single(f=>f.RelativePath==AppPaths.RelativeFiles[2]).InstalledHash=Payload.Hash(oldDesktop);
                using(var stream=File.Create(upgrade.StatePath))new DataContractJsonSerializer(typeof(InstallState)).WriteObject(stream,oldState);
                string upgradeConfig=Path.Combine(AppPaths.DriverDirectory(upgradeRoot),"codex-controls.ini");
                File.WriteAllText(upgradeConfig,"[Controls]\r\nLeftHoldMs=1550\r\n[RayLock]\r\nEnabled=1\r\n[DesktopStream]\r\nEnabled=1\r\nTargetMbps=300\r\n[VrStream]\r\nEnabled=1\r\n[Unknown]\r\nKeep=yes\r\n");var oldHash=Payload.FileHash(upgradeConfig);
                Check(Detection.Inspect(upgradeRoot).OriginalDriver.Length==original.Length,"detection sees through the published 1.3.4 modules");
                var newState=upgrade.Install(upgradeRoot,s=>{});
                Check(newState.Version==Payload.AppVersion&&Payload.FileHash(AppPaths.Within(upgradeRoot,AppPaths.RelativeFiles[0]))==Payload.HandHash&&Payload.FileHash(AppPaths.Within(upgradeRoot,AppPaths.RelativeFiles[2]))==Payload.DesktopHash,"previous hand and desktop modules upgraded to this release");
                Check(!File.Exists(Path.Combine(upgradeService,LegacyQuality.DllName))&&!File.Exists(Path.Combine(upgradeService,LegacyQuality.MapName))&&newState.QualityRoot==null&&Installer.ReadState(upgrade.StatePath).QualityRoot==null,"previous quality module and mapping removed; record no longer mentions it");
                Check(File.ReadAllText(Path.Combine(upgradeService,"PICO Streaming Service.exe"))=="service stays","streaming service files untouched");
                Check(Payload.FileHash(upgradeConfig)==oldHash&&Profile.Load(AppPaths.DriverDirectory(upgradeRoot))["Controls/LeftHoldMs"]=="1550","upgrade preserves old config byte-for-byte");
                upgrade.Uninstall(s=>{});Check(Payload.FileHash(AppPaths.Within(upgradeRoot,AppPaths.RelativeFiles[2]))==Payload.OriginalSdkHash&&Payload.FileHash(AppPaths.Within(upgradeRoot,AppPaths.RelativeFiles[0]))==Payload.OriginalDriverHash,"uninstall after upgrade restores originals");
            }
            // Legacy quality cleanup (1.2-1.3.4 put nvEncodeAPI64.dll into the streaming service folder).
            string qRoot=Fixture(run,"legacy quality PICO",original,sdk),qHome=Path.Combine(run,"legacy quality app"),qService=Path.Combine(run,"legacy quality service");Directory.CreateDirectory(qService);
            string qDll=Path.Combine(qService,LegacyQuality.DllName),qMap=Path.Combine(qService,LegacyQuality.MapName);
            byte[] recordedQuality=Encoding.UTF8.GetBytes("quality module recorded by an older install");
            var q=new Installer(qHome,true);
            Action<string> recordQuality=version=>{var st=Installer.ReadState(q.StatePath);st.QualityRoot=qService;st.QualityHash=Payload.Hash(recordedQuality);st.Version=version;using(var stream=File.Create(q.StatePath))new DataContractJsonSerializer(typeof(InstallState)).WriteObject(stream,st);};
            Action plantQuality=()=>{File.WriteAllBytes(qDll,recordedQuality);File.WriteAllBytes(qMap,LegacyQuality.Mapping(qRoot));};
            q.Install(qRoot,s=>{});recordQuality("1.3.4");plantQuality();
            q.FailAfter=1;Reject(()=>q.Install(qRoot,s=>{}),"install failure right after removing the legacy DLL");q.FailAfter=-1;
            Check(File.Exists(qDll)&&Payload.FileHash(qDll)==Payload.Hash(recordedQuality)&&Installer.ReadState(q.StatePath).QualityRoot==qService,"rollback restores legacy quality DLL and record");
            q.Install(qRoot,s=>{});
            Check(!File.Exists(qDll)&&!File.Exists(qMap)&&Installer.ReadState(q.StatePath).QualityRoot==null&&Installer.ReadState(q.StatePath).QualityHash==null,"repair removes recorded legacy quality files");
            Check(!Directory.GetFiles(qService).Any(),"no retired or staged leftovers in the service folder");
            recordQuality("1.3.4");File.WriteAllText(qDll,"foreign module");File.WriteAllText(qMap,"[Quality]\r\nConfigPath=elsewhere\r\n");
            q.Install(qRoot,s=>{});
            Check(File.ReadAllText(qDll)=="foreign module"&&File.Exists(qMap)&&Installer.ReadState(q.StatePath).QualityRoot==null,"foreign encoder files are never deleted and never block install");
            File.Delete(qDll);File.Delete(qMap);
            recordQuality("1.3.4");plantQuality();q.Uninstall(s=>{});
            Check(!File.Exists(qDll)&&!File.Exists(qMap)&&!File.Exists(q.StatePath)&&Payload.FileHash(AppPaths.Within(qRoot,AppPaths.RelativeFiles[0]))==Payload.OriginalDriverHash,"uninstall of a 1.3.x record also removes its quality files");
            // PICO Connect repair restores its originals and deletes our backing files.
            Action revert=()=>{File.WriteAllBytes(AppPaths.Within(qRoot,AppPaths.RelativeFiles[0]),original);File.WriteAllBytes(AppPaths.Within(qRoot,AppPaths.RelativeFiles[2]),sdk);
                foreach(var f in new[]{AppPaths.Within(qRoot,AppPaths.RelativeFiles[1]),AppPaths.Within(qRoot,AppPaths.RelativeFiles[3]),qDll,qMap})if(File.Exists(f))File.Delete(f);};
            q.Install(qRoot,s=>{});revert();q.Install(qRoot,s=>{});
            Check(Payload.FileHash(AppPaths.Within(qRoot,AppPaths.RelativeFiles[0]))==Payload.HandHash&&Payload.FileHash(AppPaths.Within(qRoot,AppPaths.RelativeFiles[2]))==Payload.DesktopHash,"repair after PICO restored its originals reinstalls everything");
            revert();q.Uninstall(s=>{});
            Check(!File.Exists(q.StatePath)&&Payload.FileHash(AppPaths.Within(qRoot,AppPaths.RelativeFiles[0]))==Payload.OriginalDriverHash,"uninstall after PICO restored its originals clears the record");
            // A PICO update leaves a record for the previous PICO version (exactly the 1.3.4-on-20.6.5 case).
            byte[] oldDriver=Encoding.UTF8.GetBytes("previous PICO driver"),oldSdk=Encoding.UTF8.GetBytes("previous PICO sdk"),oldBacking=Encoding.UTF8.GetBytes("previous patched driver");
            Action ageRecord=()=>{
                var aged=Installer.ReadState(q.StatePath);
                foreach(var f in aged.Files){if(f.RelativePath==AppPaths.RelativeFiles[0])f.OriginalHash=Payload.Hash(oldDriver);if(f.RelativePath==AppPaths.RelativeFiles[2])f.OriginalHash=Payload.Hash(oldSdk);if(f.RelativePath==AppPaths.RelativeFiles[1])f.InstalledHash=Payload.Hash(oldBacking);}
                aged.Version="1.3.4";aged.QualityRoot=qService;aged.QualityHash=Payload.Hash(recordedQuality);
                File.WriteAllBytes(Path.Combine(q.Home,"backups","driver.original"),oldDriver);File.WriteAllBytes(Path.Combine(q.Home,"backups","sdk.original"),oldSdk);
                using(var stream=File.Create(q.StatePath))new DataContractJsonSerializer(typeof(InstallState)).WriteObject(stream,aged);
            };
            q.Install(qRoot,s=>{});ageRecord();revert();
            Check(q.Superseded(Installer.ReadState(q.StatePath)),"1.3.4 record with quality root and removed quality files is superseded");
            var upgraded=q.Install(qRoot,s=>{});
            Check(upgraded.Version==Payload.AppVersion&&upgraded.QualityRoot==null&&upgraded.Files.Single(f=>f.RelativePath==AppPaths.RelativeFiles[0]).OriginalHash==Payload.OriginalDriverHash&&Payload.FileHash(Path.Combine(qHome,"backups","driver.original"))==Payload.OriginalDriverHash,"stale 1.3.4 record replaced; new originals backed up; no quality record");
            Check(Payload.FileHash(AppPaths.Within(qRoot,AppPaths.RelativeFiles[0]))==Payload.HandHash&&Payload.FileHash(AppPaths.Within(qRoot,AppPaths.RelativeFiles[2]))==Payload.DesktopHash,"upgrade after PICO update installs both modules");
            ageRecord();revert();plantQuality();
            q.Install(qRoot,s=>{});Check(!File.Exists(qDll)&&!File.Exists(qMap),"stale record whose quality DLL survived the PICO update: DLL removed");
            ageRecord();revert();File.WriteAllBytes(AppPaths.Within(qRoot,AppPaths.RelativeFiles[1]),oldBacking);
            q.Install(qRoot,s=>{});Check(Payload.FileHash(AppPaths.Within(qRoot,AppPaths.RelativeFiles[1]))==Payload.PatchedDriverHash,"leftover backing from previous version (owned) is replaced");
            ageRecord();revert();File.WriteAllBytes(AppPaths.Within(qRoot,AppPaths.RelativeFiles[1]),Encoding.UTF8.GetBytes("someone else's file"));
            Reject(()=>q.Install(qRoot,s=>{}),"unknown backing file still refused with stale record");
            Check(File.ReadAllText(AppPaths.Within(qRoot,AppPaths.RelativeFiles[1]))=="someone else's file","refused upgrade leaves unknown file untouched");File.Delete(AppPaths.Within(qRoot,AppPaths.RelativeFiles[1]));
            File.WriteAllBytes(AppPaths.Within(qRoot,AppPaths.RelativeFiles[0]),Payload.Hand);
            Check(!q.Superseded(Installer.ReadState(q.StatePath)),"record not superseded while a PICO component is still our module");
            revert();plantQuality();q.Uninstall(s=>{});
            Check(!File.Exists(q.StatePath)&&Payload.FileHash(AppPaths.Within(qRoot,AppPaths.RelativeFiles[0]))==Payload.OriginalDriverHash&&!File.Exists(qDll)&&!File.Exists(qMap),"uninstall with stale record clears it, its quality files, and keeps PICO's new originals");
            string lnk=Path.Combine(run,"快捷方式 测试","PICO 增强控制面板.lnk");Integration.Shortcut(lnk,Path.Combine(run,"独立应用","PicoEnhancements.exe"),"--manage");
            Check(File.Exists(lnk)&&new FileInfo(lnk).Length>0,"Unicode shortcut created regardless of system code page");
            string panel=Path.Combine(run,"panel");Directory.CreateDirectory(panel);using(var form=new ControlPanel(panel,true))form.SelfTest(panel);
            CalibHud.RenderSelfTest(panel);
            Check(File.Exists(Path.Combine(panel,"calib-hud-confirm.png"))&&File.Exists(Path.Combine(panel,"calib-hud-countdown.png")),"VR calibration HUD cards rendered");
            using(var form=new SetupWindow(root,true))form.Render(Path.Combine(run,"setup.png"));
            File.WriteAllText(Path.Combine(run,"result.txt"),"PASS: "+checks+" installer checks; real original component fixtures; fresh install; legacy migration; 1.3.4 upgrade; legacy quality cleanup; stale-record migration; config preservation; unrecognised file rejection; unverified-build compatibility mode; install/uninstall rollback; pristine restoration; panel self-test and setup render.");
            File.WriteAllText(Path.Combine(output,"last-package-test.txt"),run);return 0;
        }catch(Exception ex){File.WriteAllText(Path.Combine(run,"error.txt"),ex.ToString());File.WriteAllText(Path.Combine(output,"last-package-test.txt"),run);return 1;}
    }
}
