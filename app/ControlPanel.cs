using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Globalization;
using System.IO;
using System.Linq;
using System.Security.Principal;
using System.Text;
using System.Threading;
using System.Windows.Forms;

static class Profile {
    public static readonly Dictionary<string,string> Defaults = new Dictionary<string,string> {
        {"Controls/Enabled","1"},{"Controls/LeftDashboard","1"},{"Controls/LeftHoldMs","1000"},
        {"Controls/LeftPalmUpAngle","55"},{"Controls/LeftGrip","1"},
        {"Controls/RightTrigger","1"},{"Controls/ClickStabilize","1"},{"Controls/RightGrip","1"},{"Controls/GripIncludeIndex","1"},
        {"Controls/BlockOtherDashboard","1"},{"Pose/TiltEnabled","1"},{"Pose/TiltDegrees","5"},
        {"HandFilter/Enabled","1"},{"HandFilter/PositionMinCutoff","2"},{"HandFilter/PositionBeta","15"},
        {"HandFilter/RotationMinCutoff","2"},{"HandFilter/RotationBeta","3"},{"HandFilter/DerivativeCutoff","1"},
        {"HandFilter/VelocityCutoff","6"},{"HandFilter/MaxCutoff","30"},
        {"WristBridge/Enabled","1"},{"WristBridge/OpticalWeightPercent","95"},
        {"WristBridge/FingerRelaxEnabled","1"},{"WristBridge/LeftRollDeg","0"},{"WristBridge/RightRollDeg","0"},
        {"WristBridge/RightFistOvrToggle","1"},{"WristBridge/TripleFistWindowMs","3000"},
        {"WristBridge/LeftFistSpaceDrag","1"},
        {"WristBridge/RightMiddleCalib","1"},{"WristBridge/CalibDelaySec","10"},
        {"DesktopStream/Enabled","0"},{"DesktopStream/TargetMbps","60"}
    };
    // Sections of features removed in 1.4.0 (pinch lock, VR bitrate, desktop quality);
    // dropped on the next save so an old config cannot look active.
    public static readonly string[] Obsolete={"RayLock/","VrStream/","DesktopQuality/"};
    public static Dictionary<string,string> Read(string path) {
        var result=new Dictionary<string,string>(); if(!File.Exists(path)) return result;
        string section="";
        foreach(var raw in File.ReadAllLines(path,Encoding.UTF8)) {
            string line=raw.Trim().TrimStart('\uFEFF');
            if(line.Length==0||line.StartsWith(";")||line.StartsWith("#")) continue;
            if(line.StartsWith("[")&&line.EndsWith("]")) { section=line.Substring(1,line.Length-2); continue; }
            int split=line.IndexOf('='); if(split<1) continue;
            result[section+"/"+line.Substring(0,split).Trim()]=line.Substring(split+1).Trim();
        }
        return result;
    }
    public static Dictionary<string,string> Load(string directory) {
        var result=new Dictionary<string,string>(Defaults);
        foreach(string name in new[]{"codex-hand-filter.ini","codex-controls.ini"})
            foreach(var item in Read(Path.Combine(directory,name))) if(!IsObsolete(item.Key)) result[item.Key]=item.Value;
        return result;
    }
    static bool IsObsolete(string key){return Obsolete.Any(prefix=>key.StartsWith(prefix,StringComparison.Ordinal));}
    public static string Save(string directory,Dictionary<string,string> values) {
        string path=Path.Combine(directory,"codex-controls.ini");
        var merged=Read(path);
        foreach(var key in merged.Keys.Where(IsObsolete).ToList()) merged.Remove(key);
        // Desktop bitrate is read by PICO Connect, not the hand driver: it never needs a new revision.
        bool handChanged=values.Any(x=>!x.Key.StartsWith("DesktopStream/")&&(!merged.ContainsKey(x.Key)||merged[x.Key]!=x.Value));
        foreach(var item in values) merged[item.Key]=item.Value;
        string revision=!handChanged&&merged.ContainsKey("Controls/Revision")?merged["Controls/Revision"]:Guid.NewGuid().ToString("N"); merged["Controls/Revision"]=revision;
        var text=new StringBuilder("; PICO Hand Control — live settings\r\n");
        foreach(var group in merged.GroupBy(x=>x.Key.Split('/')[0])) {
            text.Append("[").Append(group.Key).Append("]\r\n");
            foreach(var item in group) text.Append(item.Key.Substring(item.Key.IndexOf('/')+1)).Append('=').Append(item.Value).Append("\r\n");
            text.Append("\r\n");
        }
        string stage=path+"."+Guid.NewGuid().ToString("N")+".tmp";
        try {
            File.WriteAllText(stage,text.ToString(),new UTF8Encoding(false));
            if(File.Exists(path)) File.Replace(stage,path,path+".previous",true);
            else File.Move(stage,path);
        } finally { if(File.Exists(stage)) File.Delete(stage); }
        return revision;
    }
}

// Owner-drawn on/off switch. Still a CheckBox, so keyboard (Space) and Checked work as usual.
sealed class ToggleSwitch : CheckBox {
    public ToggleSwitch(Size size) {
        SetStyle(ControlStyles.UserPaint|ControlStyles.AllPaintingInWmPaint|ControlStyles.OptimizedDoubleBuffer|ControlStyles.ResizeRedraw,true);
        AutoSize=false; Size=size; Text=""; Cursor=Cursors.Hand;
    }
    static Color Mix(Color a,Color b,float t){return Color.FromArgb((int)(a.R+(b.R-a.R)*t),(int)(a.G+(b.G-a.G)*t),(int)(a.B+(b.B-a.B)*t));}
    protected override void OnPaint(PaintEventArgs e) {
        var g=e.Graphics; g.SmoothingMode=SmoothingMode.AntiAlias; g.Clear(BackColor);
        float d=Height-4; var r=new RectangleF(1.5f,2,Width-3,d);
        Color track=Checked?ControlPanel.Accent:Color.FromArgb(190,200,210);
        if(!Enabled) track=Mix(track,BackColor,.6f);
        using(var path=new GraphicsPath()) {
            path.AddArc(r.X,r.Y,d,d,90,180); path.AddArc(r.Right-d,r.Y,d,d,270,180); path.CloseFigure();
            using(var brush=new SolidBrush(track)) g.FillPath(brush,path);
        }
        float k=d-6, x=Checked?r.Right-d+3:r.X+3;
        using(var knob=new SolidBrush(Enabled?Color.White:Mix(Color.White,BackColor,.3f))) g.FillEllipse(knob,x,r.Y+3,k,k);
        if(Focused&&ShowFocusCues) using(var pen=new Pen(Color.FromArgb(120,ControlPanel.Accent),1.5f) {DashStyle=DashStyle.Dot}) g.DrawRectangle(pen,0,0,Width-1,Height-1);
    }
    protected override void OnCheckedChanged(EventArgs e){base.OnCheckedChanged(e);Invalidate();}
    protected override void OnEnabledChanged(EventArgs e){base.OnEnabledChanged(e);Invalidate();}
}

sealed class ControlPanel : Form {
    readonly string directory;
    readonly bool testing;
    readonly Dictionary<string,Control> fields=new Dictionary<string,Control>();
    readonly Dictionary<string,Panel> rows=new Dictionary<string,Panel>();
    // A setting is only meaningful while its parent switch is on.
    static readonly Dictionary<string,string> Parents=new Dictionary<string,string> {
        {"Controls/LeftHoldMs","Controls/LeftDashboard"},{"Controls/LeftPalmUpAngle","Controls/LeftDashboard"},
        {"Controls/GripIncludeIndex","Controls/RightGrip"},
        {"Pose/TiltDegrees","Pose/TiltEnabled"},
        {"HandFilter/PositionMinCutoff","HandFilter/Enabled"},{"HandFilter/PositionBeta","HandFilter/Enabled"},
        {"HandFilter/RotationMinCutoff","HandFilter/Enabled"},{"HandFilter/RotationBeta","HandFilter/Enabled"},
        {"HandFilter/DerivativeCutoff","HandFilter/Enabled"},{"HandFilter/VelocityCutoff","HandFilter/Enabled"},
        {"HandFilter/MaxCutoff","HandFilter/Enabled"},
        {"WristBridge/OpticalWeightPercent","WristBridge/Enabled"},{"WristBridge/FingerRelaxEnabled","WristBridge/Enabled"},
        {"WristBridge/LeftRollDeg","WristBridge/Enabled"},{"WristBridge/RightRollDeg","WristBridge/Enabled"},
        {"WristBridge/TripleFistWindowMs","WristBridge/RightFistOvrToggle"},
        {"WristBridge/CalibDelaySec","WristBridge/RightMiddleCalib"},
        {"DesktopStream/TargetMbps","DesktopStream/Enabled"}
    };
    readonly System.Windows.Forms.Timer saveTimer=new System.Windows.Forms.Timer {Interval=500};
    readonly System.Windows.Forms.Timer statusTimer=new System.Windows.Forms.Timer {Interval=1500};
    readonly Label status=new Label(),statusDot=new Label(),masterState=new Label();
    readonly Label saved=new Label();
    readonly Label desktopStatus=new Label();
    readonly Panel content=new Panel();
    readonly List<FlowLayoutPanel> pages=new List<FlowLayoutPanel>();
    readonly List<Button> nav=new List<Button>();
    readonly ToolTip hints=new ToolTip {AutoPopDelay=15000,InitialDelay=300};
    readonly float scale;
    int current=-1;
    bool loading,dirty,saveFailed;
    string revision="";
    // Must match Version= in hand/live_controls.h publishControlsStatus().
    const string DriverVersion="28";
    public static readonly Color Ink=Color.FromArgb(27,41,56),Muted=Color.FromArgb(94,111,128),Accent=Color.FromArgb(16,119,128),
        Canvas=Color.FromArgb(243,246,249),Line=Color.FromArgb(222,229,235),Tint=Color.FromArgb(229,241,242),Night=Color.FromArgb(23,43,60);
    static readonly Color Good=Color.FromArgb(92,214,170),Wait=Color.FromArgb(244,190,92),Idle=Color.FromArgb(160,180,195),Bad=Color.FromArgb(255,120,110);
    int S(float v){return (int)Math.Round(v*scale);}
    public ControlPanel(string path,bool test,bool showDesktop=false) {
        directory=path; testing=test;
        using(var g=CreateGraphics()) scale=g.DpiX/96f;
        AutoScaleMode=AutoScaleMode.None; Font=new Font("Microsoft YaHei UI",10); ForeColor=Ink; BackColor=Canvas;
        Text=AppPaths.Name+" "+Payload.AppVersion+" · 控制面板";var appIcon=AppPaths.LoadIcon();if(appIcon!=null)Icon=appIcon; ClientSize=new Size(S(960),S(800)); MinimumSize=new Size(S(860),S(640));
        StartPosition=FormStartPosition.CenterScreen;

        // Header: title, live driver status, master switch.
        var header=new Panel {Dock=DockStyle.Top,Height=S(96),BackColor=Night};
        header.Controls.Add(new Label {Text="PICO 手势与手腕追踪增强",Font=new Font(Font.FontFamily,18,FontStyle.Bold),ForeColor=Color.White,Location=new Point(S(26),S(16)),AutoSize=true});
        statusDot.Text="●"; statusDot.AutoSize=true; statusDot.Location=new Point(S(28),S(60)); statusDot.Font=new Font(Font.FontFamily,9); statusDot.ForeColor=Idle;
        status.AutoSize=true; status.Location=new Point(S(46),S(60)); status.Font=new Font(Font.FontFamily,9); status.ForeColor=Color.FromArgb(200,218,230);
        header.Controls.Add(statusDot); header.Controls.Add(status);
        var master=new ToggleSwitch(new Size(S(56),S(30))) {BackColor=Night,Anchor=AnchorStyles.Top|AnchorStyles.Right};
        var masterTitle=new Label {Text="增强总开关",ForeColor=Color.White,Font=new Font(Font.FontFamily,10,FontStyle.Bold),AutoSize=true,Anchor=AnchorStyles.Top|AnchorStyles.Right};
        masterState.AutoSize=true; masterState.ForeColor=Color.FromArgb(187,212,225); masterState.Font=new Font(Font.FontFamily,9); masterState.Anchor=AnchorStyles.Top|AnchorStyles.Right;
        header.Controls.AddRange(new Control[]{master,masterTitle,masterState});
        hints.SetToolTip(master,"关闭：恢复 PICO 原始按键与手部姿态，防抖与下倾也一并停用。设置数值会保留。桌面码率不受影响。");
        header.Layout+=(s,e)=>{
            master.Location=new Point(header.ClientSize.Width-master.Width-S(26),S(22));
            masterTitle.Location=new Point(master.Left-S(14)-masterTitle.Width,S(20));
            masterState.Location=new Point(master.Left-S(14)-masterState.Width,S(46));
        };
        Wire("Controls/Enabled",master);

        // Sidebar navigation.
        var sidebar=new Panel {Dock=DockStyle.Left,Width=S(190),BackColor=Color.White,Padding=new Padding(0,S(14),0,S(14))};
        sidebar.Paint+=(s,e)=>{using(var pen=new Pen(Line)) e.Graphics.DrawLine(pen,sidebar.Width-1,0,sidebar.Width-1,sidebar.Height);};
        var manage=SideButton("安装管理…");
        manage.Dock=DockStyle.Bottom; manage.ForeColor=Muted;
        manage.Click+=(s,e)=>{if(dirty&&!SaveNow())return;using(var setup=new SetupWindow(Path.GetFullPath(Path.Combine(directory,@"..\..\.."))))setup.ShowDialog(this);};
        var version=new Label {Text="v"+Payload.AppVersion,Dock=DockStyle.Bottom,Height=S(26),ForeColor=Muted,Font=new Font(Font.FontFamily,8),TextAlign=ContentAlignment.MiddleLeft,Padding=new Padding(S(20),0,0,0)};
        sidebar.Controls.Add(manage); sidebar.Controls.Add(version);

        // Footer: save state and actions.
        var footer=new Panel {Dock=DockStyle.Bottom,Height=S(62),BackColor=Color.White};
        footer.Paint+=(s,e)=>{using(var pen=new Pen(Line)) e.Graphics.DrawLine(pen,0,0,footer.Width,0);};
        saved.AutoSize=false; saved.Font=new Font(Font.FontFamily,9); saved.ForeColor=Muted; saved.TextAlign=ContentAlignment.MiddleLeft;
        var apply=FooterButton("立即保存",S(108)); apply.BackColor=Accent; apply.ForeColor=Color.White; apply.Click+=(s,e)=>SaveNow();
        var reload=FooterButton("重新读取",S(100)); reload.Click+=(s,e)=>Reload();
        var defaults=FooterButton("恢复默认值",S(112));
        defaults.Click+=(s,e)=>{
            if(MessageBox.Show(this,"将全部设置恢复为默认值？\n自定义桌面码率也会关闭。","恢复默认值",MessageBoxButtons.YesNo,MessageBoxIcon.Question)!=DialogResult.Yes) return;
            LoadValues(new Dictionary<string,string>(Profile.Defaults)); QueueSave();
        };
        footer.Controls.AddRange(new Control[]{saved,defaults,reload,apply});
        footer.Layout+=(s,e)=>{
            int x=footer.ClientSize.Width-S(20), y=(footer.ClientSize.Height-apply.Height)/2;
            foreach(var b in new[]{apply,reload,defaults}){x-=b.Width;b.Location=new Point(x,y);x-=S(10);}
            saved.SetBounds(S(20),0,Math.Max(S(120),x-S(30)),footer.ClientSize.Height);
        };

        content.Dock=DockStyle.Fill; content.Padding=new Padding(S(24),S(18),S(10),0);

        var wrist=Page("手腕追踪融合","◎");
        Note(wrist,"专为“PICO 体感追踪器绑手腕 + 裸手视觉手追”打造：视野内以视觉精准定位并吸收惯性漂移，手移到胸前盲区、身后或转头脱离视野时由手腕追踪器无缝接管，不再卡死或突变。\n未佩戴手腕追踪器时，也可单独使用下方的 OVR 呼出与空间拖拽手势。");
        Section(wrist,"手腕追踪器 + 视觉手追融合");
        Toggle(wrist,"启用手腕追踪与视觉手追融合","自动识别 SteamVR 中的 LeftWrist / RightWrist 追踪点，在视野内外平滑过渡手部位置与自然待机手掌朝向。","WristBridge/Enabled");
        Number(wrist,"视野正前方视觉位置权重","%；默认 95%。手在眼前正中央采用此权重，移向视野外围时自动平滑降至 10%，移出视野降至 0%（全动捕接管）。","WristBridge/OpticalWeightPercent",50,95,5,0);
        Toggle(wrist,"脱离视野时保持原手指姿势并防反折","手移出视野时维持脱视前的自然手指弯曲角度，压制视野边缘外翻，重新入视时平滑过渡。","WristBridge/FingerRelaxEnabled");
        Number(wrist,"左手视野外手掌旋转微调","度；沿前臂轴旋转左手待机朝向，适配不同绑带佩戴角度。默认 0°。","WristBridge/LeftRollDeg",-180,180,5,1);
        Number(wrist,"右手视野外手掌旋转微调","度；沿前臂轴旋转右手待机朝向，适配不同绑带佩戴角度。默认 0°。","WristBridge/RightRollDeg",-180,180,5,1);
        Section(wrist,"VRChat / OVR 快捷手势增强");
        Toggle(wrist,"右手四指全握拳 3 次 → 呼出 / 隐藏 OVR Toolkit","3 秒内四指全弯曲握拳 3 次（不受“抓取要求食指参与”开关影响），发送双手 Grip 双击开关 OVR 面板。","WristBridge/RightFistOvrToggle");
        Number(wrist,"三连握拳识别窗口","毫秒；默认 3000（3 秒内完成 3 次四指全握拳生效，超时自动清零防误触）。","WristBridge/TripleFistWindowMs",1000,5000,500,0);
        Toggle(wrist,"左手拇指 + 小指接触 → OVRAS 空间高度拖拽（左 Y 键）","按住左 Y 键拖拽上下高度；2 秒内连续触碰 3 次自动触发左 Y 键双击重置空间高度；未装 OVRAS 可关闭。","WristBridge/LeftFistSpaceDrag");
        Toggle(wrist,"左手四指全握拳 3 次 → 眼前弹窗延时全身校准","在三连握拳窗口内左手四指全弯曲握拳 3 次（不受“要求食指参与”影响），VR 眼前弹出 4 秒确认框，再握拳 1 次即显示倒计时并自动齐按左右双扳机。","WristBridge/RightMiddleCalib");
        Number(wrist,"全身校准倒计时","秒；默认 10 秒，确认后留足时间摆好校准姿势。","WristBridge/CalibDelaySec",2,15,1,0);

        var gestures=Page("手势与射线","✋");
        Section(gestures,"左手 · Dashboard 与侧键抓取");
        Toggle(gestures,"掌心朝上 + 拇指食指捏合 → Dashboard","掌心朝上时捏合并保持，达到持续时间后打开一次 Dashboard。必须是食指最靠近拇指，半握的手不会误触发。","Controls/LeftDashboard");
        Number(gestures,"持续时间","毫秒；默认 1000（1 秒）。捏合轻微晃动不会让计时重新开始。","Controls/LeftHoldMs",0,3000,100,0);
        Number(gestures,"掌心朝上允许倾斜","度；0° 为正朝上，值越大越宽松，默认 55°。","Controls/LeftPalmUpAngle",15,75,5,0);
        Toggle(gestures,"左手弯曲 → 左 Grip 侧键抓取","将左手手指弯曲转换为左手柄侧键 Grip（关闭下方“要求食指参与”时，左手后三指弯曲即可触发）。","Controls/LeftGrip");
        Section(gestures,"右手 · 点击与侧键抓取");
        Toggle(gestures,"食指捏合 → 扳机","用于点击和拖拽，捏合后立即按下，张开即松开。","Controls/RightTrigger");
        Toggle(gestures,"右手弯曲 → 右 Grip 侧键抓取","将右手手指弯曲转换为右手柄侧键 Grip。","Controls/RightGrip");
        Toggle(gestures,"抓取时要求食指参与（同时作用于左右手）","开启：四指都需弯曲；关闭：左右手均只看中指、无名指、小指后三指（不影响右手四指握拳 3 次开 OVR）。","Controls/GripIncludeIndex");
        Section(gestures,"双手 · 防偏移与射线");
        Toggle(gestures,"双手捏合点击防偏移（左右手同步）","左右手在捏合瞬间均停在手指合拢前的位置，轻点不偏、双手稳定手感一致；明显移动手时立即跟随，不影响拖拽。","Controls/ClickStabilize");
        Toggle(gestures,"模拟手柄下倾","旋转整个手势模拟手柄，让射线更贴合自然手势，可用于 Dashboard 和 OVR Toolkit。","Pose/TiltEnabled");
        Number(gestures,"下倾角度","度；正数向下，负数向上。默认 5°。","Pose/TiltDegrees",-45,45,1,1);
        Section(gestures,"PICO 自带手势");
        Toggle(gestures,"屏蔽 PICO 系统手势","屏蔽 PICO 翻掌、掌心菜单等 System 输入，避免与左手 Dashboard 冲突。","Controls/BlockOtherDashboard");
        Note(gestures,"总开关开启时，PICO 自带的手部模拟扳机、按键和摇杆始终被屏蔽，只保留上面的手势；实体手柄不受影响。\n设置自动保存，运行中的驱动约 1 秒内读取，关闭面板后仍然有效。");

        var smooth=Page("整手防抖","〰");
        Note(smooth,"滤波作用于整只模拟手柄的位置和朝向，手指骨骼与手势识别保持原样。\n截止频率越低，静止时越稳但移动越迟缓；Beta 越大，快速移动时越跟手。");
        Toggle(smooth,"整手自适应滤波","同时平滑左右手。","HandFilter/Enabled");
        Section(smooth,"位置");
        Number(smooth,"最低截止频率","Hz；默认 2。降低后静止位置更平稳。","HandFilter/PositionMinCutoff",.5m,15,.1m,2);
        Number(smooth,"Beta","默认 15。提高后快速移动更跟手。","HandFilter/PositionBeta",0,100,1,1);
        Section(smooth,"旋转");
        Number(smooth,"最低截止频率","Hz；默认 2。降低后方向更平稳。","HandFilter/RotationMinCutoff",.5m,15,.1m,2);
        Number(smooth,"Beta","默认 3。提高后快速转手更灵敏。","HandFilter/RotationBeta",0,30,.5m,1);
        Section(smooth,"高级");
        Number(smooth,"运动变化平滑频率","Hz；默认 1。控制自适应强度变化的平滑程度。","HandFilter/DerivativeCutoff",.1m,10,.1m,2);
        Number(smooth,"预测速度平滑频率","Hz；默认 6。降低后预测速度变化更平缓。","HandFilter/VelocityCutoff",1,30,.5m,1);
        Number(smooth,"最高截止频率","Hz；默认 30。限制快速运动时的滤波上限。","HandFilter/MaxCutoff",15,60,1,1);

        var desktop=Page("桌面串流","▭");
        Note(desktop,"设置 PICO 互联中电脑桌面的目标视频码率。修改后请在头显里关闭电脑桌面再重新打开，使新值生效。\n首次安装后需重启 PICO 互联，桌面码率模块才会加载。");
        Toggle(desktop,"使用自定义桌面码率","关闭时使用头显请求的系统默认值。","DesktopStream/Enabled");
        Number(desktop,"每个桌面的目标码率","Mbps；5–300，可按 0.5 调整。","DesktopStream/TargetMbps",5,300,.5m,1);
        Section(desktop,"桌面模块状态");
        desktopStatus.Tag="card"; desktopStatus.AutoSize=true; desktopStatus.Margin=new Padding(0,0,0,S(10));
        desktopStatus.Padding=new Padding(S(16),S(12),S(12),S(12)); desktopStatus.ForeColor=Ink; desktopStatus.BackColor=Color.White; desktopStatus.Font=new Font(Font.FontFamily,9);
        desktopStatus.Paint+=Border; desktop.Controls.Add(desktopStatus);
        Note(desktop,"这是目标码率，画面简单时实际流量可能更低；多个桌面分别使用这个目标。码率越高，带宽和解码负担越大。\n面板显示的是最近一次打开桌面时提交的值，不是实时网速。VR 游戏串流不受影响，仍使用 PICO 互联自己的设置。");

        foreach(var page in pages) content.Controls.Add(page);
        Controls.Add(content); Controls.Add(sidebar); Controls.Add(footer); Controls.Add(header);
        foreach(var b in Enumerable.Reverse(nav)) { b.Dock=DockStyle.Top; sidebar.Controls.Add(b); }
        SelectPage(showDesktop?pages.Count-1:0);

        saveTimer.Tick+=(s,e)=>SaveNow(); statusTimer.Tick+=(s,e)=>UpdateStatus();
        FormClosing+=(s,e)=>{saveTimer.Stop(); if(dirty&&!SaveNow()) e.Cancel=true;};
        FormClosed+=(s,e)=>{statusTimer.Stop();saveTimer.Dispose();statusTimer.Dispose();hints.Dispose();};
        Reload(); if(!testing) statusTimer.Start();
    }
    void Border(object sender,PaintEventArgs e){var c=(Control)sender;using(var pen=new Pen(Line)) e.Graphics.DrawRectangle(pen,0,0,c.Width-1,c.Height-1);}
    Button FooterButton(string text,int width) {
        var b=new Button {Text=text,Size=new Size(width,S(36)),FlatStyle=FlatStyle.Flat,BackColor=Color.FromArgb(236,241,245),Cursor=Cursors.Hand};
        b.FlatAppearance.BorderSize=0; return b;
    }
    Button SideButton(string text) {
        var b=new Button {Text=text,Height=S(46),FlatStyle=FlatStyle.Flat,TextAlign=ContentAlignment.MiddleLeft,Padding=new Padding(S(16),0,0,0),Cursor=Cursors.Hand,BackColor=Color.White,ForeColor=Ink};
        b.FlatAppearance.BorderSize=0; b.FlatAppearance.MouseOverBackColor=Color.FromArgb(240,245,247); return b;
    }
    void SelectPage(int index) {
        current=index;
        for(int i=0;i<pages.Count;i++) {
            bool on=i==index; pages[i].Visible=on;
            nav[i].BackColor=on?Tint:Color.White; nav[i].ForeColor=on?Accent:Ink;
            nav[i].Font=new Font(Font.FontFamily,10,on?FontStyle.Bold:FontStyle.Regular); nav[i].Invalidate();
        }
    }
    FlowLayoutPanel Page(string title,string glyph) {
        var flow=new FlowLayoutPanel {Dock=DockStyle.Fill,AutoScroll=true,FlowDirection=FlowDirection.TopDown,WrapContents=false,Padding=new Padding(0,0,0,S(20)),Visible=false};
        flow.SizeChanged+=(s,e)=>Fit(flow); flow.ControlAdded+=(s,e)=>Fit(flow);
        int index=pages.Count; pages.Add(flow);
        var b=SideButton(glyph+"   "+title); b.Click+=(s,e)=>SelectPage(index);
        b.Paint+=(s,e)=>{if(current==index) using(var brush=new SolidBrush(Accent)) e.Graphics.FillRectangle(brush,0,S(8),S(4),b.Height-S(16));};
        nav.Add(b);
        return flow;
    }
    // Width of page items: fixed scroll-bar allowance so content does not jump when it appears.
    int ItemWidth(FlowLayoutPanel flow){return Math.Max(S(480),flow.Width-SystemInformation.VerticalScrollBarWidth-S(16));}
    void Fit(FlowLayoutPanel flow) {
        int w=ItemWidth(flow);
        flow.SuspendLayout();
        foreach(Control child in flow.Controls) {
            var row=child as Panel;
            if(row!=null) { row.Width=w; FitRow(row); continue; }
            var label=child as Label;
            if(label!=null&&label.Tag!=null) { label.MinimumSize=new Size(w,0); label.MaximumSize=new Size(w,0); }
        }
        flow.ResumeLayout();
    }
    void FitRow(Panel row) {
        var title=(Label)row.Controls[0]; var info=(Label)row.Controls[1]; var input=(Control)row.Tag;
        int text=Math.Max(S(200),row.Width-S(40)-input.Width-S(40));
        title.MaximumSize=new Size(text,0); info.MaximumSize=new Size(text,0);
        title.Location=new Point(S(18),S(12)); info.Location=new Point(S(18),title.Bottom+S(4));
        row.Height=Math.Max(S(62),info.Bottom+S(12));
        input.Location=new Point(row.Width-input.Width-S(20),(row.Height-input.Height)/2);
    }
    void Section(FlowLayoutPanel flow,string title) {
        flow.Controls.Add(new Label {Text=title,AutoSize=true,ForeColor=Muted,Font=new Font(Font.FontFamily,9,FontStyle.Bold),Margin=new Padding(S(2),flow.Controls.Count==0?S(2):S(14),0,S(6))});
    }
    Panel Row(FlowLayoutPanel flow,string key,string title,string detail,Control input) {
        var row=new Panel {Size=new Size(S(640),S(62)),BackColor=Color.White,Margin=new Padding(0,0,0,S(6)),Tag=input};
        row.Paint+=Border;
        row.Controls.Add(new Label {Text=title,AutoSize=true,Font=new Font(Font.FontFamily,10,FontStyle.Bold),BackColor=Color.White});
        row.Controls.Add(new Label {Text=detail,AutoSize=true,Font=new Font(Font.FontFamily,9),ForeColor=Muted,BackColor=Color.White});
        row.Controls.Add(input); rows[key]=row; flow.Controls.Add(row); return row;
    }
    void Wire(string key,ToggleSwitch box){fields[key]=box;box.CheckedChanged+=(s,e)=>{UpdateEnabled();QueueSave();};}
    void Toggle(FlowLayoutPanel flow,string title,string detail,string key) {
        var box=new ToggleSwitch(new Size(S(50),S(26))) {BackColor=Color.White};
        Row(flow,key,title,detail,box); Wire(key,box);
    }
    void Number(FlowLayoutPanel flow,string title,string detail,string key,decimal min,decimal max,decimal step,int places) {
        var number=new NumericUpDown {Minimum=min,Maximum=max,Increment=step,DecimalPlaces=places,Width=S(110),TextAlign=HorizontalAlignment.Right};
        number.ValueChanged+=(s,e)=>{QueueSave();if(key.StartsWith("DesktopStream/"))UpdateDesktopStatus();};
        Row(flow,key,title,detail,number); fields[key]=number;
    }
    void Note(FlowLayoutPanel flow,string text) {
        flow.Controls.Add(new Label {Text=text,Tag="note",AutoSize=true,Margin=new Padding(0,S(4),0,S(10)),Padding=new Padding(S(14),S(10),S(12),S(10)),ForeColor=Muted,BackColor=Tint,Font=new Font(Font.FontFamily,9)});
    }
    bool On(string key){return ((CheckBox)fields[key]).Checked;}
    void UpdateEnabled() {
        bool master=On("Controls/Enabled");
        masterState.Text=master?"已启用 · 使用本工具的手势":"已暂停 · 使用 PICO 原始手势";
        foreach(var item in rows) {
            string parent; bool enabled=item.Key.StartsWith("DesktopStream/")||master;
            if(Parents.TryGetValue(item.Key,out parent)) enabled&=On(parent);
            item.Value.Enabled=enabled;
        }
        if(IsHandleCreated) UpdateDesktopStatus();
    }
    void QueueSave() { if(loading) return; dirty=true;saveFailed=false;saveTimer.Stop(); if(!testing) saveTimer.Start(); saved.Text="正在编辑… 修改将自动保存"; }
    void LoadValues(Dictionary<string,string> values) {
        loading=true;
        try {
            foreach(var field in fields) {
                string value; if(!values.TryGetValue(field.Key,out value)) value=Profile.Defaults[field.Key];
                var check=field.Value as CheckBox;
                if(check!=null) check.Checked=value=="1";
                else {
                    var num=(NumericUpDown)field.Value; decimal v;
                    if(!decimal.TryParse(value,NumberStyles.Float,CultureInfo.InvariantCulture,out v)) v=decimal.Parse(Profile.Defaults[field.Key],CultureInfo.InvariantCulture);
                    num.Value=Math.Max(num.Minimum,Math.Min(num.Maximum,v));
                }
            }
        } finally {loading=false;}
        UpdateEnabled();
    }
    void Reload() {
        try {
            saveTimer.Stop();var values=Profile.Load(directory);LoadValues(values);
            values.TryGetValue("Controls/Revision",out revision);dirty=false;saveFailed=false;
            saved.Text="✓ 自动保存已开启";UpdateStatus();
        } catch(Exception ex) { saved.Text="读取失败："+ex.Message;saveFailed=true; }
    }
    Dictionary<string,string> Values() {
        var result=new Dictionary<string,string>();
        foreach(var field in fields) {
            var check=field.Value as CheckBox;
            result[field.Key]=check!=null?(check.Checked?"1":"0"):((NumericUpDown)field.Value).Value.ToString(CultureInfo.InvariantCulture);
        }
        return result;
    }
    public bool SaveNow() {
        saveTimer.Stop();
        try {
            revision=Profile.Save(directory,Values());dirty=false;saveFailed=false;
            saved.Text="✓ 已保存  "+DateTime.Now.ToString("HH:mm:ss")+" · 关闭面板后仍然有效";UpdateStatus();return true;
        } catch(Exception ex) {saveFailed=true;saved.Text="保存失败，请点“立即保存”重试：\n"+ex.Message;return false;}
    }
    void SetStatus(Color color,string text){statusDot.ForeColor=color;status.Text=text;}
    void UpdateStatus() {
        UpdateDesktopStatus();
        if(testing) {SetStatus(Idle,"预览模式 · 手势约 1 秒生效；桌面码率下次打开时生效");return;}
        try {
            if(saveFailed) {SetStatus(Bad,"保存失败 · 修改尚未写入");return;}
            var processes=Process.GetProcessesByName("vrserver");
            bool running=processes.Length>0;var ids=processes.Select(p=>p.Id).ToArray();foreach(var p in processes) p.Dispose();
            if(!running) {SetStatus(Idle,"SteamVR 未运行 · 已保存的设置将在下次启动时生效");return;}
            string path=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"PicoHandControl","driver-status.ini");
            var state=Profile.Read(path);string version,pid,applied;int processId;
            bool fresh=File.Exists(path)&&(DateTime.UtcNow-File.GetLastWriteTimeUtc(path)).TotalSeconds<10;
            bool loaded=fresh&&state.TryGetValue("Driver/Version",out version)&&version==DriverVersion&&state.TryGetValue("Driver/ProcessId",out pid)&&int.TryParse(pid,out processId)&&ids.Contains(processId);
            if(!loaded) SetStatus(Wait,"等待驱动连接 · 若刚完成安装，请重启 SteamVR");
            else if(!dirty&&state.TryGetValue("Driver/AppliedRevision",out applied)&&applied==(revision??"")) SetStatus(Good,"驱动已连接 v"+DriverVersion+" · 当前设置已生效");
            else SetStatus(Wait,"驱动已连接 v"+DriverVersion+" · 正在应用最新设置…");
        } catch(Exception) { SetStatus(Idle,"暂时无法读取驱动状态 · 可继续保存设置"); }
    }
    void UpdateDesktopStatus() {
        if(testing) {desktopStatus.Text="桌面模块：预览模式\n配置：系统默认\n最近提交：等待桌面串流启动";return;}
        try {
            bool enabled=On("DesktopStream/Enabled");
            int kbps=(int)(((NumericUpDown)fields["DesktopStream/TargetMbps"]).Value*1000);
            string summary="配置："+(enabled?(kbps/1000.0).ToString("0.###")+" Mbps / 桌面":"系统默认")+(dirty?"（尚未保存）":"");
            string folder=Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData),"PicoHandControl");
            Dictionary<string,string> state=null;
            if(Directory.Exists(folder))foreach(string path in Directory.GetFiles(folder,"desktop-status-*.ini").OrderByDescending(File.GetLastWriteTimeUtc)) {
                var candidate=Profile.Read(path);string pid;int id;
                if(!candidate.TryGetValue("Desktop/ProcessId",out pid)||!int.TryParse(pid,out id))continue;
                try {using(var p=Process.GetProcessById(id)) {
                    if(p.HasExited||(p.ProcessName!="PICO Connect TMP"&&p.ProcessName!="PICO Connect")||File.GetLastWriteTimeUtc(path)<p.StartTime.ToUniversalTime())continue;
                    state=candidate;break;
                }}catch(ArgumentException){}catch(InvalidOperationException){}
            }
            if(state==null){desktopStatus.Text="桌面模块：尚未加载，请重启 PICO 互联\n"+summary+"\n等待桌面串流启动。";return;}
            Func<string,string> get=key=>state.ContainsKey("Desktop/"+key)?state["Desktop/"+key]:"";
            string hook=get("Hook");
            if(hook!="ready"){desktopStatus.Text="桌面模块：未启用（"+hook+"）\n"+summary+"\n仍使用 PICO 默认流程；请检查安装版本。";return;}
            if(get("MaxTargetKbps")!="300000"){desktopStatus.Text="桌面模块：旧版仍在运行，请重启 PICO 互联以启用 300 Mbps 上限。\n"+summary;return;}
            string last=get("LastStart");
            if(last==""){desktopStatus.Text="桌面模块：已加载 v"+get("Version")+"\n"+summary+"\n等待下一次打开电脑桌面。";return;}
            bool changed=get("Changed")=="1",accepted=get("SdkCode")=="0";
            string detail=changed?"自定义 "+(int.Parse(get("TargetKbps"))/1000.0).ToString("0.###")+" Mbps / 桌面":"系统默认";
            if(!changed&&get("OriginalKbps")!="")detail+="（请求 "+String.Join(" / ",get("OriginalKbps").Split(',').Select(v=>(int.Parse(v)/1000.0).ToString("0.###")))+" Mbps）";
            if(!accepted)detail+=" · SDK 返回错误 "+get("SdkCode");
            bool pending=(get("Enabled")=="1")!=enabled||(enabled&&get("TargetKbps")!=kbps.ToString(CultureInfo.InvariantCulture));
            string note=pending?"设置已更改：请关闭并重新打开头显中的电脑桌面。":changed&&accepted?"SDK 已接受提交；实际编码目标需结合串流日志确认。":get("Reason")=="system-default"?"当前使用头显请求值。":"本次未覆盖："+get("Reason");
            desktopStatus.Text="桌面模块：已加载 v"+get("Version")+"\n"+summary+"\n最近提交："+detail+"（"+last+"）\n"+note;
        } catch(Exception) {desktopStatus.Text="暂时无法读取桌面模块状态。设置仍可保存；请重新打开电脑桌面后再检查。";}
    }
    public void SelfTest(string output) {
        if(fields.Count!=Profile.Defaults.Count) throw new Exception("Missing controls");
        if(pages.Count!=4) throw new Exception("Expected exactly four pages: wrist fusion, gestures, smoothing, desktop");
        string target=Path.Combine(directory,"codex-controls.ini");
        if(File.Exists(target)) throw new Exception("Opening panel unexpectedly wrote settings");
        if(Profile.Defaults.Keys.Any(k=>Profile.Obsolete.Any(o=>k.StartsWith(o)))) throw new Exception("Removed feature still has defaults");
        if(Parents.Any(p=>!fields.ContainsKey(p.Key)||!(fields[p.Value] is CheckBox))) throw new Exception("Dependency refers to a missing switch");
        if(((NumericUpDown)fields["Controls/LeftHoldMs"]).Value!=1000) throw new Exception("Left hold changed");
        if(!On("Controls/Enabled")||!On("WristBridge/Enabled")) throw new Exception("Master and wrist fusion switches should start on");
        if(On("DesktopStream/Enabled")||rows["DesktopStream/TargetMbps"].Enabled) throw new Exception("Desktop override must default off and disable its bitrate");
        // Dependencies: child rows follow their parent switch; master switch pauses hand/wrist/gesture/smoothing pages only.
        ((CheckBox)fields["WristBridge/Enabled"]).Checked=false;
        if(rows["WristBridge/OpticalWeightPercent"].Enabled||rows["WristBridge/FingerRelaxEnabled"].Enabled||!rows["WristBridge/RightFistOvrToggle"].Enabled) throw new Exception("Wrist fusion children should follow WristBridge/Enabled only");
        ((CheckBox)fields["WristBridge/Enabled"]).Checked=true;
        ((CheckBox)fields["WristBridge/RightFistOvrToggle"]).Checked=false;
        if(rows["WristBridge/TripleFistWindowMs"].Enabled) throw new Exception("Triple fist window should follow RightFistOvrToggle");
        ((CheckBox)fields["WristBridge/RightFistOvrToggle"]).Checked=true;
        ((CheckBox)fields["Controls/LeftDashboard"]).Checked=false;
        if(rows["Controls/LeftHoldMs"].Enabled||!rows["Controls/RightTrigger"].Enabled) throw new Exception("Left hold should follow the Dashboard switch only");
        ((CheckBox)fields["Controls/LeftDashboard"]).Checked=true;
        ((CheckBox)fields["Controls/Enabled"]).Checked=false;
        if(rows["WristBridge/Enabled"].Enabled||rows["Controls/RightTrigger"].Enabled||rows["HandFilter/Enabled"].Enabled||!rows["DesktopStream/Enabled"].Enabled) throw new Exception("Master switch should pause hand and wrist settings only");
        ((CheckBox)fields["Controls/Enabled"]).Checked=true;
        if(!rows["Controls/LeftHoldMs"].Enabled||!rows["WristBridge/OpticalWeightPercent"].Enabled) throw new Exception("Rows not re-enabled");
        dirty=false; saveTimer.Stop();
        ((CheckBox)fields["DesktopStream/Enabled"]).Checked=true;
        if(!rows["DesktopStream/TargetMbps"].Enabled) throw new Exception("Bitrate not enabled with override");
        ((NumericUpDown)fields["DesktopStream/TargetMbps"]).Value=60.5m;
        ((CheckBox)fields["Controls/RightGrip"]).Checked=false;
        ((NumericUpDown)fields["HandFilter/PositionBeta"]).Value=20;
        if(!SaveNow()) throw new Exception("Save failed");
        var first=Profile.Read(target);
        if(first["Controls/RightGrip"]!="0"||first["HandFilter/PositionBeta"]!="20") throw new Exception("Wrong saved values");
        if(first["DesktopStream/Enabled"]!="1"||first["DesktopStream/TargetMbps"]!="60.5") throw new Exception("Desktop values not saved");
        // A 1.3.x config: unknown future keys survive, removed-feature sections do not.
        File.WriteAllText(target,File.ReadAllText(target)+"[RayLock]\r\nEnabled=1\r\n[VrStream]\r\nEnabled=1\r\n[DesktopQuality]\r\nMaxQp=12\r\n",new UTF8Encoding(false));
        if(Profile.Load(directory).Keys.Any(k=>k.StartsWith("RayLock/"))) throw new Exception("Obsolete keys reported as live settings");
        Profile.Save(directory,new Dictionary<string,string>{{"Future/Unknown","keep"}});
        ((CheckBox)fields["DesktopStream/Enabled"]).Checked=false;
        ((NumericUpDown)fields["HandFilter/PositionBeta"]).Value=15;
        ((CheckBox)fields["Controls/RightGrip"]).Checked=true;
        if(!SaveNow()||!File.Exists(target+".previous")) throw new Exception("Atomic replacement failed");
        var second=Profile.Read(target);
        if(second["Controls/Revision"]==first["Controls/Revision"]) throw new Exception("Revision did not change");
        if(second["DesktopStream/Enabled"]!="0"||second["Future/Unknown"]!="keep") throw new Exception("Disable or unknown setting preservation failed");
        if(second.Keys.Any(k=>Profile.Obsolete.Any(o=>k.StartsWith(o)))) throw new Exception("Obsolete sections were not dropped on save");
        ((NumericUpDown)fields["DesktopStream/TargetMbps"]).Value=300;
        SaveNow();if(Profile.Read(target)["Controls/Revision"]!=second["Controls/Revision"])throw new Exception("Desktop change reset hand driver revision");
        ((CheckBox)fields["Controls/Enabled"]).Checked=false;SaveNow();
        if(Profile.Read(target)["Controls/Enabled"]!="0"||Profile.Read(target)["Controls/Revision"]==second["Controls/Revision"])throw new Exception("Master switch not saved as a hand change");
        ((CheckBox)fields["Controls/Enabled"]).Checked=true;
        ((NumericUpDown)fields["Controls/LeftHoldMs"]).Value=1200;
        saveTimer.Start();var watch=Stopwatch.StartNew();
        while(dirty&&watch.ElapsedMilliseconds<2000) {Application.DoEvents();Thread.Sleep(10);}
        if(dirty||Profile.Read(target)["Controls/LeftHoldMs"]!="1200"||Profile.Read(target)["Controls/Enabled"]!="1") throw new Exception("Autosave timer failed");
        ((NumericUpDown)fields["Controls/LeftHoldMs"]).Value=1000;SaveNow();
        Reload();Show();Application.DoEvents();
        if(((NumericUpDown)fields["DesktopStream/TargetMbps"]).Value!=300)throw new Exception("300 Mbps setting did not survive reload");
        for(int i=0;i<pages.Count;i++) {
            SelectPage(i);Application.DoEvents();
            var flow=pages[i]; var last=flow.Controls[flow.Controls.Count-1];
            foreach(Control c in flow.Controls) if(c.Right>flow.ClientSize.Width+1) throw new Exception("Page "+i+" item wider than the page");
            using(var bitmap=new Bitmap(Width,Height)) {DrawToBitmap(bitmap,new Rectangle(Point.Empty,Size));bitmap.Save(Path.Combine(output,"panel-"+i+".png"),ImageFormat.Png);}
            flow.ScrollControlIntoView(last);Application.DoEvents();
            using(var bitmap=new Bitmap(Width,Height)) {DrawToBitmap(bitmap,new Rectangle(Point.Empty,Size));bitmap.Save(Path.Combine(output,"panel-"+i+"-bottom.png"),ImageFormat.Png);}
        }
        ((CheckBox)fields["Controls/Enabled"]).Checked=false;Application.DoEvents();SelectPage(0);ScrollFirstPageTop();
        using(var bitmap=new Bitmap(Width,Height)) {DrawToBitmap(bitmap,new Rectangle(Point.Empty,Size));bitmap.Save(Path.Combine(output,"panel-paused.png"),ImageFormat.Png);}
        dirty=false;saveTimer.Stop();
        Close();
        File.WriteAllText(Path.Combine(output,"panel-test-result.txt"),"PASS: "+fields.Count+" controls; no startup write; desktop default off; dependencies; master pauses hand pages only; desktop values saved; disable works; unknown settings preserved; obsolete 1.3.x sections dropped; atomic backup; new revision; master switch; autosave timer; reload; "+pages.Count+" page renders including scroll bottoms.");
    }
    void ScrollFirstPageTop(){pages[0].AutoScrollPosition=new Point(0,0);Application.DoEvents();}
}
