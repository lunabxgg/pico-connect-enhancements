using System;
using System.Diagnostics;
using System.Drawing.Drawing2D;
using System.Collections.Generic;
using System.ComponentModel;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.Principal;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using System.Windows.Forms;

enum StepState { Pending, Active, Done, Error }

// One numbered step of the setup guide: badge, title, explanation, actions on the right.
sealed class StepCard : Panel {
    public readonly Label Title=new Label(),Detail=new Label();
    public readonly FlowLayoutPanel Actions=new FlowLayoutPanel();
    static readonly Color Green=Color.FromArgb(32,150,105),Red=Color.FromArgb(200,70,60),Grey=Color.FromArgb(198,207,215);
    readonly int number;readonly float scale;readonly Font badge;
    StepState state=StepState.Pending;
    int S(float v){return (int)Math.Round(v*scale);}
    public StepCard(int number,string title,float scale,Font font){
        this.number=number;this.scale=scale;badge=new Font(font.FontFamily,11,FontStyle.Bold);
        BackColor=Color.White;DoubleBuffered=true;Margin=new Padding(0,0,0,S(8));Height=S(80);
        Title.Text=title;Title.AutoSize=true;Title.Font=new Font(font.FontFamily,11,FontStyle.Bold);Title.BackColor=Color.White;
        Detail.AutoSize=true;Detail.Font=new Font(font.FontFamily,9.5f);Detail.BackColor=Color.White;
        Actions.AutoSize=true;Actions.AutoSizeMode=AutoSizeMode.GrowAndShrink;Actions.WrapContents=false;Actions.BackColor=Color.White;Actions.Margin=Padding.Empty;
        Controls.Add(Title);Controls.Add(Detail);Controls.Add(Actions);
    }
    public StepState State{get{return state;}}
    public void Set(StepState value,string detail){
        state=value;Detail.Text=detail;
        Detail.ForeColor=value==StepState.Error?Red:value==StepState.Pending?ControlPanel.Muted:ControlPanel.Ink;
        Title.ForeColor=value==StepState.Pending?ControlPanel.Muted:ControlPanel.Ink;
        PerformLayout();Invalidate();
    }
    protected override void OnLayout(LayoutEventArgs e){
        base.OnLayout(e);
        int left=S(66),right=Width-S(18);
        var a=Actions.GetPreferredSize(Size.Empty);Actions.Size=a;
        int text=Math.Max(S(220),right-left-(a.Width>0?a.Width+S(18):0));
        Title.MaximumSize=new Size(text,0);Detail.MaximumSize=new Size(text,0);
        Title.Location=new Point(left,S(14));Detail.Location=new Point(left,Title.Bottom+S(5));
        int h=Math.Max(Math.Max(S(74),Detail.Bottom+S(14)),a.Height+S(28));
        if(Height!=h)Height=h;
        Actions.Location=new Point(right-a.Width,(h-a.Height)/2);
    }
    protected override void OnPaint(PaintEventArgs e){
        base.OnPaint(e);var g=e.Graphics;g.SmoothingMode=SmoothingMode.AntiAlias;
        using(var pen=new Pen(ControlPanel.Line))g.DrawRectangle(pen,0,0,Width-1,Height-1);
        if(state==StepState.Active)using(var bar=new SolidBrush(ControlPanel.Accent))g.FillRectangle(bar,0,0,S(4),Height);
        Color c=state==StepState.Done?Green:state==StepState.Error?Red:state==StepState.Active?ControlPanel.Accent:Grey;
        var r=new Rectangle(S(20),S(14),S(32),S(32));
        using(var fill=new SolidBrush(c))g.FillEllipse(fill,r);
        string mark=state==StepState.Done?"✓":state==StepState.Error?"!":number.ToString();
        TextRenderer.DrawText(g,mark,badge,r,Color.White,TextFormatFlags.HorizontalCenter|TextFormatFlags.VerticalCenter|TextFormatFlags.NoPadding);
    }
}

sealed class SetupWindow : Form {
    public const string ProjectUrl="https://github.com/lunabxgg/pico-connect-enhancements";
    enum Phase { Idle, Working, Done, Failed }
    readonly bool testing;
    readonly string autoAction;
    readonly float scale;
    readonly StepCard findStep,closeStep,installStep,useStep;
    readonly Button browse,closeApps,install,openPanel,launchPico,remove;
    readonly TextBox log=new TextBox();
    readonly LinkLabel logToggle=new LinkLabel();
    readonly FlowLayoutPanel flow=new FlowLayoutPanel();
    readonly System.Windows.Forms.Timer poll=new System.Windows.Forms.Timer{Interval=1000};
    string root="",compatError,failure,busyKey="";
    Compatibility compatible;
    List<string> busy=new List<string>();
    InstallState installed;
    Phase phase=Phase.Idle;
    bool working{get{return phase==Phase.Working;}}
    int S(float v){return (int)Math.Round(v*scale);}

    public SetupWindow(string root=null,bool test=false,string action=null){
        testing=test;autoAction=action;
        using(var g=CreateGraphics())scale=g.DpiX/96f;
        AutoScaleMode=AutoScaleMode.None;Font=new Font("Microsoft YaHei UI",10);ForeColor=ControlPanel.Ink;BackColor=ControlPanel.Canvas;
        Text=AppPaths.Name+" "+Payload.AppVersion+" · 安装向导";var appIcon=AppPaths.LoadIcon();if(appIcon!=null)Icon=appIcon;ClientSize=new Size(S(880),S(720));MinimumSize=new Size(S(760),S(600));
        StartPosition=FormStartPosition.CenterScreen;

        var header=new Panel{Dock=DockStyle.Top,Height=S(104),BackColor=ControlPanel.Night};
        header.Controls.Add(new Label{Text="PICO 手势与手腕追踪增强",Font=new Font(Font.FontFamily,18,FontStyle.Bold),ForeColor=Color.White,Location=new Point(S(26),S(16)),AutoSize=true});
        header.Controls.Add(new Label{Text="手腕追踪器 + 视觉手追融合增强分支 · 按下面 4 步完成安装，大约 1 分钟。",ForeColor=Color.FromArgb(200,218,230),Location=new Point(S(29),S(56)),AutoSize=true});
        header.Controls.Add(new Label{Text="v"+Payload.AppVersion+"  ·  Windows 64 位  ·  已验证 PICO 互联 "+Payload.PicoVersion+"，其他版本自动适配",ForeColor=Color.FromArgb(150,178,196),Font=new Font(Font.FontFamily,8.5f),Location=new Point(S(29),S(80)),AutoSize=true});

        var footer=new Panel{Dock=DockStyle.Bottom,Height=S(58),BackColor=Color.White};
        footer.Paint+=(s,e)=>{using(var pen=new Pen(ControlPanel.Line))e.Graphics.DrawLine(pen,0,0,footer.Width,0);};
        var note=new Label{Text="开源社区工具，与 PICO 官方无关，使用风险自负。",AutoSize=true,ForeColor=ControlPanel.Muted,Font=new Font(Font.FontFamily,9)};
        var home=Small("项目主页");home.Click+=(s,e)=>OpenUnelevated(ProjectUrl);
        var help=Small("使用说明与许可");help.Click+=(s,e)=>ShowHelp();
        remove=Small("卸载并恢复原版");remove.ForeColor=Color.FromArgb(170,60,50);
        remove.Click+=async(s,e)=>{
            if(MessageBox.Show(this,"卸载增强并把 PICO 互联恢复为原始文件？\n你的设置文件会保留在 PICO 目录中。","卸载",MessageBoxButtons.YesNo,MessageBoxIcon.Question)!=DialogResult.Yes)return;
            await Operate(true);
        };
        footer.Controls.AddRange(new Control[]{note,home,help,remove});
        footer.Layout+=(s,e)=>{
            int x=footer.ClientSize.Width-S(18),y=(footer.ClientSize.Height-help.Height)/2;
            foreach(var b in new[]{remove,help,home}){if(!b.Visible)continue;x-=b.Width;b.Location=new Point(x,y);x-=S(8);}
            note.Location=new Point(S(22),(footer.ClientSize.Height-note.Height)/2);
        };

        flow.Dock=DockStyle.Fill;flow.FlowDirection=FlowDirection.TopDown;flow.WrapContents=false;flow.AutoScroll=true;flow.Padding=new Padding(S(24),S(18),S(10),S(16));
        flow.SizeChanged+=(s,e)=>Fit();

        findStep=new StepCard(1,"找到 PICO 互联",scale,Font);
        browse=Action("选择目录…",false);browse.Click+=(s,e)=>{
            using(var d=new FolderBrowserDialog{Description="选择 PICO 互联的安装目录（里面有 openvr_driver 文件夹）",SelectedPath=this.root})
                if(d.ShowDialog(this)==DialogResult.OK){this.root=d.SelectedPath;InspectRoot();RefreshSteps();}
        };
        findStep.Actions.Controls.Add(browse);

        closeStep=new StepCard(2,"完全退出 PICO 互联、SteamVR 和 VRChat",scale,Font);
        closeApps=Action("帮我关闭",false);closeApps.Click+=(s,e)=>CloseApps();
        closeStep.Actions.Controls.Add(closeApps);

        installStep=new StepCard(3,"安装增强",scale,Font);
        install=Action("安装",true);install.Click+=async(s,e)=>await Operate(false);
        installStep.Actions.Controls.Add(install);

        useStep=new StepCard(4,"开始使用",scale,Font);
        launchPico=Action("启动 PICO 互联",false);launchPico.Click+=(s,e)=>{var exe=PicoExe();if(exe!=null)OpenUnelevated(exe);};
        openPanel=Action("打开控制面板",true);openPanel.Click+=(s,e)=>OpenPanel();
        useStep.Actions.Controls.Add(launchPico);useStep.Actions.Controls.Add(openPanel);

        logToggle.Text="显示安装日志";logToggle.AutoSize=true;logToggle.LinkColor=ControlPanel.Muted;logToggle.Margin=new Padding(S(2),S(4),0,S(6));
        logToggle.LinkClicked+=(s,e)=>ShowLog(!log.Visible);
        log.Multiline=true;log.ReadOnly=true;log.ScrollBars=ScrollBars.Vertical;log.BackColor=Color.White;log.Height=S(130);log.Visible=false;log.Font=new Font(Font.FontFamily,9);

        flow.Controls.AddRange(new Control[]{findStep,closeStep,installStep,useStep,logToggle,log});
        Controls.Add(flow);Controls.Add(footer);Controls.Add(header);

        this.root=PickRoot(root);
        installed=testing?null:SafeState();
        InspectRoot();UpdateBusy();RefreshSteps();
        poll.Tick+=(s,e)=>{if(UpdateBusy())RefreshSteps();};
        Shown+=async(s,e)=>{
            Fit();if(!testing)poll.Start();
            if(autoAction=="install")await Operate(false);else if(autoAction=="uninstall")await Operate(true);
        };
        FormClosing+=(s,e)=>{if(working)e.Cancel=true;};
        FormClosed+=(s,e)=>{poll.Stop();poll.Dispose();};
    }

    Button Action(string text,bool primary){
        var b=new Button{Text=text,AutoSize=true,AutoSizeMode=AutoSizeMode.GrowAndShrink,MinimumSize=new Size(S(110),S(38)),Padding=new Padding(S(10),0,S(10),0),
            FlatStyle=FlatStyle.Flat,Cursor=Cursors.Hand,Margin=new Padding(S(8),0,0,0),
            BackColor=primary?ControlPanel.Accent:Color.FromArgb(232,238,243),ForeColor=primary?Color.White:ControlPanel.Ink,
            Font=new Font(Font.FontFamily,10,primary?FontStyle.Bold:FontStyle.Regular)};
        b.FlatAppearance.BorderSize=0;
        b.EnabledChanged+=(s,e)=>{b.BackColor=!b.Enabled?Color.FromArgb(236,239,242):primary?ControlPanel.Accent:Color.FromArgb(232,238,243);};
        return b;
    }
    Button Small(string text){
        var b=new Button{Text=text,AutoSize=true,AutoSizeMode=AutoSizeMode.GrowAndShrink,MinimumSize=new Size(0,S(34)),Padding=new Padding(S(8),0,S(8),0),
            FlatStyle=FlatStyle.Flat,Cursor=Cursors.Hand,BackColor=Color.FromArgb(240,244,247)};
        b.FlatAppearance.BorderSize=0;return b;
    }
    void Fit(){
        int w=Math.Max(S(560),flow.ClientSize.Width-flow.Padding.Horizontal-SystemInformation.VerticalScrollBarWidth);
        flow.SuspendLayout();
        foreach(Control c in flow.Controls)if(c is StepCard||c==log)c.Width=w;
        flow.ResumeLayout();
    }
    void ShowLog(bool show){log.Visible=show;logToggle.Text=show?"隐藏安装日志":"显示安装日志";if(show)flow.ScrollControlIntoView(log);}
    void Append(string text){
        if(IsDisposed)return;
        if(InvokeRequired){try{BeginInvoke(new Action<string>(Append),text);}catch(InvalidOperationException){}return;}
        log.AppendText(text+Environment.NewLine);
    }
    static InstallState SafeState(){try{return Installer.ReadState(AppPaths.State);}catch{return null;}}

    // Prefer the given folder; otherwise the first detected folder that is compatible.
    static string PickRoot(string preferred){
        if(!String.IsNullOrWhiteSpace(preferred))return preferred;
        var candidates=Detection.Candidates();
        foreach(var c in candidates){try{Detection.Inspect(c);return c;}catch{}}
        return candidates.FirstOrDefault()??"";
    }
    string PicoExe(){
        if(String.IsNullOrWhiteSpace(root))return null;
        try{return new[]{"PICO Connect TMP.exe","PICO Connect.exe"}.Select(n=>Path.Combine(root,n)).FirstOrDefault(File.Exists);}catch{return null;}
    }
    void InspectRoot(){
        try{compatible=Detection.Inspect(root);compatError=null;}
        catch(Exception ex){compatible=null;compatError=Explain(ex.Message);}
    }
    string Explain(string message){
        if(String.IsNullOrWhiteSpace(root)||!Directory.Exists(root))
            return "没有找到 PICO 互联。请先安装 PICO 互联；如果装在了其他位置，点“选择目录”找到它的安装文件夹。";
        if(message.Contains("无法识别")){
            string version=null;var exe=PicoExe();
            try{if(exe!=null)version=FileVersionInfo.GetVersionInfo(exe).ProductVersion;}catch{}
            return "无法识别这个 PICO 互联"+(String.IsNullOrEmpty(version)?"":"（"+version+"）")+"的驱动或 SDK 文件，可能是文件损坏或结构变化太大。为安全起见不会安装，也没有改动任何文件。\n可以先在 PICO 互联里修复 / 重装，再重新打开本向导；仍然不行请到“项目主页”反馈你的版本号。";
        }
        if(message.Contains("不是完整的 PICO 互联安装目录"))
            return "这个文件夹不是 PICO 互联的安装目录。请选择包含 openvr_driver 文件夹的那一层（默认在 C:\\Program Files\\PICO Connect TMP）。";
        return message;
    }
    static string Friendly(string process){
        switch(process){
            case "vrserver":case "vrcompositor":return "SteamVR";
            case "VRChat":return "VRChat";
            case "PICO Connect TMP":case "PICO Connect":return "PICO 互联";
            default:return "另一个已打开的增强工具窗口";
        }
    }
    // Returns true when the set of running programs changed.
    bool UpdateBusy(){
        var now=new List<string>();
        if(!testing)foreach(var p in Detection.BusyProcesses())using(p)now.Add(Friendly(p.ProcessName));
        now=now.Distinct().ToList();
        string key=String.Join("|",now);if(key==busyKey)return false;
        busyKey=key;busy=now;return true;
    }
    void CloseApps(){
        if(busy.Count==0)return;
        if(MessageBox.Show(this,"将强制关闭："+String.Join("、",busy)+"。\nSteamVR / VRChat 中未保存的内容会丢失。继续吗？","帮我关闭",MessageBoxButtons.YesNo,MessageBoxIcon.Warning)!=DialogResult.Yes)return;
        var failed=new List<string>();
        foreach(var p in Detection.BusyProcesses())using(p){
            try{p.Kill();p.WaitForExit(5000);}catch(Exception){failed.Add(Friendly(p.ProcessName));}
        }
        UpdateBusy();RefreshSteps();
        if(failed.Count>0)MessageBox.Show(this,"没能关闭："+String.Join("、",failed.Distinct())+"。\n请手动退出：PICO 互联要在屏幕右下角托盘图标上右键 → 退出。","帮我关闭",MessageBoxButtons.OK,MessageBoxIcon.Information);
    }

    void RefreshSteps(){
        if(IsDisposed)return;
        bool found=compatible!=null,closed=busy.Count==0,done=phase==Phase.Done,isInstalled=done||installed!=null;
        SuspendLayout();
        // 1. Find
        if(found)findStep.Set(StepState.Done,"已找到 PICO 互联 "+compatible.Version+(compatible.Verified?"，与本工具兼容。":"。"+compatible.Summary+"如果安装后有问题，可以随时卸载恢复原版。")+"\n"+compatible.Root);
        else findStep.Set(StepState.Error,compatError+(String.IsNullOrWhiteSpace(root)?"":"\n当前目录："+root));
        browse.Enabled=!working;
        // 2. Close programs (frozen once installed in this session)
        if(done||closed)closeStep.Set(StepState.Done,done?"安装时相关程序均已退出。":"已全部退出，可以安装。");
        else closeStep.Set(found?StepState.Active:StepState.Pending,"仍在运行："+String.Join("、",busy)+"。\nPICO 互联只关窗口不够：要在屏幕右下角托盘图标上右键 → 退出。也可以点“帮我关闭”。");
        closeApps.Visible=!done&&!closed;closeApps.Enabled=!working;
        // 3. Install
        bool ready=found&&closed&&!working;
        string current=installed==null?null:installed.Version;
        if(phase==Phase.Working){installStep.Set(StepState.Active,"正在安装，请稍候…（不要关闭此窗口）");install.Text="安装中…";}
        else if(done){installStep.Set(StepState.Done,"安装完成：v"+Payload.AppVersion+"。PICO 原始文件已备份，可随时点下方“卸载并恢复原版”还原。");install.Text="重新安装";}
        else if(phase==Phase.Failed){installStep.Set(StepState.Error,"安装没有完成："+failure+"\n按提示处理后再点一次“安装”。点下方“显示安装日志”可查看详细过程。");install.Text="重试";}
        else if(current==Payload.AppVersion){installStep.Set(StepState.Done,"已安装 v"+current+"。如果 PICO 互联更新后手势失效，点“修复”重新安装即可。");install.Text="修复";}
        else if(current!=null){installStep.Set(ready?StepState.Active:StepState.Pending,"已安装 v"+current+"，可以更新到 v"+Payload.AppVersion+"，设置会保留。\n点击后 Windows 会询问是否允许更改，请选择“是”。");install.Text="更新";}
        else{installStep.Set(ready?StepState.Active:StepState.Pending,(ready?"":"完成上面两步后即可安装。\n")+"安装需要管理员权限：点击后 Windows 会询问是否允许更改，请选择“是”。\n安装前会自动备份 PICO 原始文件，可随时卸载恢复。");install.Text="安装";}
        install.Enabled=ready;
        // 4. Use
        useStep.Set(isInstalled?StepState.Active:StepState.Pending,
            "① 启动 PICO 互联连接头显，打开“手势追踪”（佩戴手腕追踪器时一并连接全身追踪）\n② 启动 SteamVR，放下手柄、抬起双手即可体验手腕追踪与裸手融合\n右手四指握拳 3 次开关 OVR；左手四指握拳 3 次弹出校准倒计时；左手小指拖拽高度。");
        launchPico.Enabled=isInstalled&&!working&&PicoExe()!=null&&!busy.Contains("PICO 互联");
        openPanel.Enabled=isInstalled&&!working;
        remove.Visible=installed!=null;remove.Enabled=!working;
        launchPico.Visible=openPanel.Visible=isInstalled;
        ResumeLayout();Fit();
    }

    async Task Operate(bool uninstall){
        if(testing||working)return;
        if(!Program.IsAdmin){
            try{Program.Elevate(uninstall?"uninstall":"install",root);Close();}
            catch(Win32Exception ex){
                failure=ex.NativeErrorCode==1223?"你取消了 Windows 的管理员确认。再点一次，并在弹窗中选择“是”。":"无法获得管理员权限："+ex.Message;
                phase=Phase.Failed;RefreshSteps();
            }
            return;
        }
        phase=Phase.Working;failure=null;ShowLog(true);RefreshSteps();
        string selected=root;
        try{
            await Task.Run(()=>{var engine=new Installer(AppPaths.Home);if(uninstall)engine.Uninstall(Append);else engine.Install(selected,Append);});
            if(uninstall){Program.ScheduleCleanup();phase=Phase.Idle;MessageBox.Show(this,"已卸载，PICO 互联已恢复为原始文件。","卸载完成",MessageBoxButtons.OK,MessageBoxIcon.Information);Application.Exit();return;}
            phase=Phase.Done;installed=SafeState();
            Append("安装完成。下一步：启动 PICO 互联，打开手势追踪，再启动 SteamVR。");
        }catch(Exception ex){
            Append(ex.Message);Program.Log(ex);failure=ex.Message;phase=Phase.Failed;
        }finally{
            if(!IsDisposed){InspectRoot();UpdateBusy();RefreshSteps();}
        }
    }
    void OpenPanel(){
        if(testing)return;
        try{
            if(Installer.ReadState(AppPaths.State)==null)throw new IOException("请先完成第 3 步安装。");
            if(!(Owner is ControlPanel))Program.LaunchInstalled("");
            Close();
        }catch(Exception ex){Append(ex.Message);ShowLog(true);}
    }
    // Started through Explorer so PICO Connect / the browser do not inherit administrator rights.
    static void OpenUnelevated(string target){
        try{Process.Start(new ProcessStartInfo("explorer.exe","\""+target+"\""){UseShellExecute=false});}catch(Exception ex){Program.Log(ex);}
    }
    void ShowHelp(){
        using(var dialog=new Form{Text="使用说明与许可",Size=new Size(S(860),S(700)),StartPosition=FormStartPosition.CenterParent,Font=Font}){
            var tabs=new TabControl{Dock=DockStyle.Fill};dialog.Controls.Add(tabs);
            foreach(var item in new[]{new[]{"使用说明","release-readme.txt"},new[]{"第三方许可","third-party.txt"}}){
                var page=new TabPage(item[0]);var text=new TextBox{Dock=DockStyle.Fill,Multiline=true,ReadOnly=true,ScrollBars=ScrollBars.Vertical,BackColor=Color.White};
                using(var stream=Assembly.GetExecutingAssembly().GetManifestResourceStream(item[1]))using(var reader=new StreamReader(stream,Encoding.UTF8))text.Text=reader.ReadToEnd();
                page.Controls.Add(text);tabs.TabPages.Add(page);
            }
            dialog.ShowDialog(this);
        }
    }
    void Save(string file){Application.DoEvents();using(var bitmap=new Bitmap(Width,Height)){DrawToBitmap(bitmap,new Rectangle(Point.Empty,Size));bitmap.Save(file);}}
    // Package test: render the guide before install, with programs still running, after a failure and after install.
    public void Render(string file){
        Show();Fit();RefreshSteps();
        if(compatible==null)throw new Exception("Setup guide did not accept the compatible fixture: "+compatError);
        if(!install.Enabled||installStep.State!=StepState.Active||useStep.State!=StepState.Pending||openPanel.Enabled)throw new Exception("Fresh guide should offer only the install step");
        Save(file);
        string stem=Path.Combine(Path.GetDirectoryName(file),Path.GetFileNameWithoutExtension(file));
        busy=new List<string>{"PICO 互联","SteamVR"};RefreshSteps();
        if(install.Enabled||!closeApps.Visible||closeStep.State!=StepState.Active)throw new Exception("Install must wait until programs are closed");
        Save(stem+"-busy.png");
        busy=new List<string>();phase=Phase.Failed;failure="请先退出以下程序，然后再次点击安装：vrserver。";RefreshSteps();
        if(installStep.State!=StepState.Error||!install.Enabled)throw new Exception("Failure should be shown with a retry");
        phase=Phase.Done;RefreshSteps();
        if(installStep.State!=StepState.Done||useStep.State!=StepState.Active||!openPanel.Enabled||closeApps.Visible)throw new Exception("Finished guide should point to next steps");
        Save(stem+"-done.png");
        root=Path.Combine(Path.GetTempPath(),"no-pico-here-"+Guid.NewGuid().ToString("N"));InspectRoot();phase=Phase.Idle;RefreshSteps();
        if(findStep.State!=StepState.Error||install.Enabled||!findStep.Detail.Text.Contains("没有找到"))throw new Exception("Missing PICO should be explained");
        Save(stem+"-missing.png");
        phase=Phase.Idle;Close();
    }
}
static class Program {
    public static bool IsAdmin {get{return new WindowsPrincipal(WindowsIdentity.GetCurrent()).IsInRole(WindowsBuiltInRole.Administrator);}}
    public static void Log(Exception error){try{Directory.CreateDirectory(AppPaths.UserData);File.AppendAllText(Path.Combine(AppPaths.UserData,"application-error.log"),DateTime.Now.ToString("s")+" "+error+Environment.NewLine);}catch{}}
    public static void Elevate(string action,string root){
        string encoded=Convert.ToBase64String(Encoding.UTF8.GetBytes(root??""));
        Process.Start(new ProcessStartInfo(Assembly.GetExecutingAssembly().Location,"--"+action+" --root64 "+encoded+" --wait-parent "+Process.GetCurrentProcess().Id){UseShellExecute=true,Verb="runas"});
    }
    public static void LaunchInstalled(string args){Process.Start(new ProcessStartInfo(AppPaths.Exe,args+" --wait-parent "+Process.GetCurrentProcess().Id){UseShellExecute=true});}
    public static void ScheduleCleanup(){
        string own=Assembly.GetExecutingAssembly().Location;
        if(!String.Equals(AppPaths.Canonical(own),AppPaths.Canonical(AppPaths.Exe),StringComparison.OrdinalIgnoreCase)){
            // Uninstalled from another copy (e.g. the downloaded exe): the installed one is not running, remove it now.
            try{RemoveInstalledFiles(AppPaths.IsOurApp);}catch(Exception ex){Log(ex);}
            return;
        }
        string helper=Path.Combine(Path.GetTempPath(),"PicoEnhancements-cleanup-"+Guid.NewGuid().ToString("N")+".exe");File.Copy(own,helper);
        Process.Start(new ProcessStartInfo(helper,"--cleanup "+Process.GetCurrentProcess().Id+" "+Payload.FileHash(own)){UseShellExecute=false,CreateNoWindow=true,WindowStyle=ProcessWindowStyle.Hidden});
    }
    [DllImport("kernel32.dll",CharSet=CharSet.Unicode,SetLastError=true)]static extern bool MoveFileEx(string source,string destination,int flags);
    static int Cleanup(string[] args){
        if(args.Length!=3||!IsAdmin||Path.GetFileName(Assembly.GetExecutingAssembly().Location).IndexOf("PicoEnhancements-cleanup-",StringComparison.Ordinal)!=0)return 2;
        int pid;if(!Int32.TryParse(args[1],out pid))return 2;
        try{using(var p=Process.GetProcessById(pid))if(!p.WaitForExit(30000))return 3;}catch(ArgumentException){}
        if(File.Exists(AppPaths.State))return 4;
        RemoveInstalledFiles(exe=>Payload.FileHash(exe)==args[2]);
        MoveFileEx(Assembly.GetExecutingAssembly().Location,null,4);return 0;
    }
    // After uninstall (no install record): remove the app copy and the verified original backups.
    static void RemoveInstalledFiles(Func<string,bool> isOurExe){
        if(File.Exists(AppPaths.State))return;
        AppPaths.RejectLinks(AppPaths.Home);
        if(File.Exists(AppPaths.Exe)&&isOurExe(AppPaths.Exe))File.Delete(AppPaths.Exe);
        // Backups are deleted only while they are still recognisably PICO's own components.
        string driverBackup=AppPaths.Within(AppPaths.Home,"backups/driver.original"),sdkBackup=AppPaths.Within(AppPaths.Home,"backups/sdk.original");
        if(File.Exists(driverBackup)&&PeImage.IsPicoDriver(File.ReadAllBytes(driverBackup)))File.Delete(driverBackup);
        if(File.Exists(sdkBackup)&&PeImage.IsPicoSdk(File.ReadAllBytes(sdkBackup)))File.Delete(sdkBackup);
        string backup=AppPaths.Within(AppPaths.Home,"backups");if(Directory.Exists(backup)&&!Directory.EnumerateFileSystemEntries(backup).Any())Directory.Delete(backup);
        if(Directory.Exists(AppPaths.Home)&&!Directory.EnumerateFileSystemEntries(AppPaths.Home).Any())Directory.Delete(AppPaths.Home);
    }
    [STAThread]static int Main(string[] args){
        try{
            if(args.Length>0&&args[0]=="--cleanup")return Cleanup(args);
            if(args.Length>0&&args[0]=="--calib-hud")return CalibHud.Run();
            int waitIndex=Array.IndexOf(args,"--wait-parent"),parentId;
            if(waitIndex>=0&&waitIndex+1<args.Length&&Int32.TryParse(args[waitIndex+1],out parentId))try{using(var parent=Process.GetProcessById(parentId))if(!parent.WaitForExit(15000))throw new IOException("旧窗口尚未退出，请关闭后重新打开。");}catch(ArgumentException){}
            Application.EnableVisualStyles();Application.SetCompatibleTextRenderingDefault(false);
            if(args.Length>=4&&args.Length<=5&&args[0]=="--self-test")return PackageTests.Run(args[1],args[2],args[3],args.Length==5?args[4]:null);
            bool created;using(var mutex=new Mutex(true,"Local\\PicoEnhancementsApplication",out created)){
                if(!created){MessageBox.Show("PICO 增强应用已经打开，请从任务栏切换到该窗口。",AppPaths.Name);return 0;}
                string root=null;int rootIndex=Array.IndexOf(args,"--root64");if(rootIndex>=0&&rootIndex+1<args.Length)root=Encoding.UTF8.GetString(Convert.FromBase64String(args[rootIndex+1]));
                string action=args.Contains("--install")?"install":args.Contains("--uninstall")?"uninstall":null;
                var state=Installer.ReadState(AppPaths.State);
                if(action!=null||args.Contains("--manage")||state==null){Application.Run(new SetupWindow(root??(state==null?null:state.PicoRoot),false,action));return 0;}
                try{Detection.Inspect(state.PicoRoot);}catch{Application.Run(new SetupWindow(state.PicoRoot));return 0;}
                if(!IsAdmin){Elevate("panel",state.PicoRoot);return 0;}
                Application.Run(new ControlPanel(AppPaths.DriverDirectory(state.PicoRoot),false,args.Contains("--desktop")));return 0;
            }
        }catch(Exception ex){Log(ex);if(args.Contains("--self-test")){return 1;}MessageBox.Show(ex.Message,AppPaths.Name,MessageBoxButtons.OK,MessageBoxIcon.Error);return 1;}
    }
}
