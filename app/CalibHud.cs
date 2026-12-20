using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Imaging;
using System.Globalization;
using System.IO;
using System.Runtime.InteropServices;
using System.Threading;

// On-demand SteamVR Head-Locked HUD overlay for FBT delayed calibration.
// Spawned by driver_pico.dll only when the user taps Right Middle+Thumb 3x within 2s,
// and exits immediately once the countdown finishes or times out (zero background resident cost).
static class CalibHud {
    const int WidthPx = 880, HeightPx = 280;
    const uint HmdDeviceIndex = 0;
    const int VRApplication_Overlay = 2;

    [StructLayout(LayoutKind.Sequential)]
    struct HmdMatrix34 {
        public float m0, m1, m2, m3;
        public float m4, m5, m6, m7;
        public float m8, m9, m10, m11;
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    static extern IntPtr LoadLibraryW(string path);
    [DllImport("kernel32.dll", CharSet = CharSet.Ansi, SetLastError = true)]
    static extern IntPtr GetProcAddress(IntPtr module, string procName);
    [DllImport("kernel32.dll")]
    static extern bool FreeLibrary(IntPtr module);

    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    delegate uint VRInitInternalFn(ref int error, int appType);
    [UnmanagedFunctionPointer(CallingConvention.Cdecl)]
    delegate void VRShutdownInternalFn();
    [UnmanagedFunctionPointer(CallingConvention.Cdecl, CharSet = CharSet.Ansi)]
    delegate IntPtr VRGetGenericInterfaceFn(string version, ref int error);

    [UnmanagedFunctionPointer(CallingConvention.StdCall, CharSet = CharSet.Ansi)]
    delegate int CreateOverlayFn(string key, string name, out ulong handle);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate int DestroyOverlayFn(ulong handle);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate int SetOverlayAlphaFn(ulong handle, float alpha);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate int SetOverlayWidthFn(ulong handle, float widthMeters);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate int SetOverlayTransformRelativeFn(ulong handle, uint trackedDevice, ref HmdMatrix34 transform);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate int ShowOverlayFn(ulong handle);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate int HideOverlayFn(ulong handle);
    [UnmanagedFunctionPointer(CallingConvention.StdCall)]
    delegate int SetOverlayRawFn(ulong handle, IntPtr buffer, uint width, uint height, uint bytesPerPixel);

    static GraphicsPath RoundedRect(RectangleF r, float radius) {
        var path = new GraphicsPath();
        float d = radius * 2f;
        path.AddArc(r.X, r.Y, d, d, 180, 90);
        path.AddArc(r.Right - d, r.Y, d, d, 270, 90);
        path.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90);
        path.AddArc(r.X, r.Bottom - d, d, d, 90, 90);
        path.CloseFigure();
        return path;
    }

    public static void DrawCard(Bitmap bmp, string phase, int remainingMs, int totalCountdownMs) {
        using (var g = Graphics.FromImage(bmp)) {
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.AntiAliasGridFit;
            g.Clear(Color.Transparent);

            var card = new RectangleF(8, 8, WidthPx - 16, HeightPx - 16);
            Color borderCol = phase == "fired" ? Color.FromArgb(92, 214, 170) : Color.FromArgb(32, 168, 178);
            using (var path = RoundedRect(card, 24f))
            using (var bg = new SolidBrush(Color.FromArgb(238, 19, 36, 50)))
            using (var pen = new Pen(borderCol, 3f)) {
                g.FillPath(bg, path);
                g.DrawPath(pen, path);
            }

            // Use GraphicsUnit.Pixel so layout is 100% DPI-independent across 100%/125%/150%/200% displays!
            using (var titleFont = new Font("Microsoft YaHei UI", 24f, FontStyle.Bold, GraphicsUnit.Pixel))
            using (var bodyFont = new Font("Microsoft YaHei UI", 22f, FontStyle.Regular, GraphicsUnit.Pixel))
            using (var hintFont = new Font("Microsoft YaHei UI", 17f, FontStyle.Regular, GraphicsUnit.Pixel))
            using (var bigFont = new Font("Microsoft YaHei UI", 64f, FontStyle.Bold, GraphicsUnit.Pixel))
            using (var firedFont = new Font("Microsoft YaHei UI", 28f, FontStyle.Bold, GraphicsUnit.Pixel))
            using (var white = new SolidBrush(Color.White))
            using (var sub = new SolidBrush(Color.FromArgb(185, 210, 226)))
            using (var accent = new SolidBrush(borderCol)) {
                if (phase == "confirm") {
                    int totalSec = Math.Max(1, (int)Math.Round(totalCountdownMs / 1000.0));
                    g.DrawString("◎  全身追踪延时校准", titleFont, accent, new PointF(38, 30));
                    var textRect = new RectangleF(38, 82, WidthPx - 76, 120);
                    g.DrawString("请再次左手握拳一次，确认进入校准模式，\n" + totalSec + " 秒后将自动齐按左右扳机键。", bodyFont, white, textRect);
                    int secLeft = Math.Max(1, (int)Math.Ceiling(remainingMs / 1000.0));
                    g.DrawString("未确认将在 " + secLeft + " 秒后自动关闭提示框", hintFont, sub, new PointF(38, 220));
                } else if (phase == "countdown") {
                    double sec = Math.Max(0.0, remainingMs / 1000.0);
                    int ceilSec = Math.Max(1, (int)Math.Ceiling(sec));
                    g.DrawString("◎  校准倒计时进行中", titleFont, accent, new PointF(38, 28));
                    g.DrawString("请张开双臂摆好校准姿势，倒计时结束自动齐按左右扳机", bodyFont, white, new PointF(38, 74));
                    g.DrawString(ceilSec + " 秒", bigFont, white, new PointF(38, 128));

                    float barX = 240, barY = 152, barW = WidthPx - 284, barH = 22;
                    int totalSec = Math.Max(1, (int)Math.Round(totalCountdownMs / 1000.0));
                    float ratio = Math.Max(0f, Math.Min(1f, (float)ceilSec / totalSec));
                    using (var trackBg = RoundedRect(new RectangleF(barX, barY, barW, barH), 11f))
                    using (var trackBrush = new SolidBrush(Color.FromArgb(75, 140, 165, 180)))
                        g.FillPath(trackBrush, trackBg);
                    float fillW = barW * (1f - ratio);
                    if (fillW >= 16f) {
                        using (var fillPath = RoundedRect(new RectangleF(barX, barY, Math.Max(22f, fillW), barH), 11f))
                            g.FillPath(accent, fillPath);
                    }
                    g.DrawString("即将触发左右双扳机齐按…", hintFont, sub, new PointF(barX, barY + 34));
                } else if (phase == "fired") {
                    g.DrawString("✓  已完成校准按键触发", titleFont, accent, new PointF(38, 48));
                    g.DrawString("已自动同时按下左右双扳机键！", firedFont, white, new PointF(38, 118));
                }
            }
        }
    }

    public static void RenderSelfTest(string dir) {
        using (var bmp = new Bitmap(WidthPx, HeightPx, PixelFormat.Format32bppArgb)) {
            DrawCard(bmp, "confirm", 4000, 10000);
            bmp.Save(Path.Combine(dir, "calib-hud-confirm.png"), ImageFormat.Png);
            DrawCard(bmp, "countdown", 7000, 10000);
            bmp.Save(Path.Combine(dir, "calib-hud-countdown.png"), ImageFormat.Png);
        }
    }

    static string FindOpenVrApi(Dictionary<string, string> state) {
        var candidates = new List<string>();
        string fromIni;
        if (state != null && state.TryGetValue("CalibHud/OpenVrApi", out fromIni) && !String.IsNullOrWhiteSpace(fromIni))
            candidates.Add(fromIni);
        try {
            var inst = Installer.ReadState(AppPaths.State);
            if (inst != null && !String.IsNullOrWhiteSpace(inst.PicoRoot))
                candidates.Add(Path.Combine(inst.PicoRoot, "openvr_api.dll"));
        } catch { }
        foreach (var root in Detection.Candidates())
            candidates.Add(Path.Combine(root, "openvr_api.dll"));
        foreach (var p in candidates)
            if (!String.IsNullOrWhiteSpace(p) && File.Exists(p)) return p;
        return null;
    }

    public static int Run() {
        bool created;
        using (var mutex = new Mutex(true, "Local\\PicoEnhancementsCalibHud", out created)) {
            if (!created) return 0;
            string iniPath = Path.Combine(AppPaths.UserData, "calib-hud.ini");
            var initial = File.Exists(iniPath) ? Profile.Read(iniPath) : null;
            string apiPath = FindOpenVrApi(initial);
            if (apiPath == null) return 0;

            IntPtr dll = LoadLibraryW(apiPath);
            if (dll == IntPtr.Zero) return 0;
            try {
                IntPtr pInit = GetProcAddress(dll, "VR_InitInternal");
                IntPtr pShut = GetProcAddress(dll, "VR_ShutdownInternal");
                IntPtr pGet  = GetProcAddress(dll, "VR_GetGenericInterface");
                if (pInit == IntPtr.Zero || pShut == IntPtr.Zero || pGet == IntPtr.Zero) return 0;

                var vrInit = (VRInitInternalFn)Marshal.GetDelegateForFunctionPointer(pInit, typeof(VRInitInternalFn));
                var vrShut = (VRShutdownInternalFn)Marshal.GetDelegateForFunctionPointer(pShut, typeof(VRShutdownInternalFn));
                var vrGet  = (VRGetGenericInterfaceFn)Marshal.GetDelegateForFunctionPointer(pGet, typeof(VRGetGenericInterfaceFn));

                int err = -1;
                for (int attempt = 0; attempt < 6; attempt++) {
                    if (Process.GetProcessesByName("vrserver").Length == 0) return 0;
                    err = 0;
                    vrInit(ref err, VRApplication_Overlay);
                    if (err == 0) break;
                    Thread.Sleep(1000);
                }
                if (err != 0) return 0;
                try {
                    IntPtr fnTable = IntPtr.Zero;
                    foreach (string ver in new[] { "FnTable:IVROverlay_029", "FnTable:IVROverlay_028", "FnTable:IVROverlay_027" }) {
                        err = 0;
                        fnTable = vrGet(ver, ref err);
                        if (fnTable != IntPtr.Zero && err == 0) break;
                    }
                    if (fnTable == IntPtr.Zero) return 0;

                    var createOverlay  = (CreateOverlayFn)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(fnTable, 1 * IntPtr.Size), typeof(CreateOverlayFn));
                    var destroyOverlay = (DestroyOverlayFn)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(fnTable, 3 * IntPtr.Size), typeof(DestroyOverlayFn));
                    var setAlpha       = (SetOverlayAlphaFn)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(fnTable, 16 * IntPtr.Size), typeof(SetOverlayAlphaFn));
                    var setWidth       = (SetOverlayWidthFn)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(fnTable, 22 * IntPtr.Size), typeof(SetOverlayWidthFn));
                    var setTransform   = (SetOverlayTransformRelativeFn)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(fnTable, 35 * IntPtr.Size), typeof(SetOverlayTransformRelativeFn));
                    var showOverlay    = (ShowOverlayFn)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(fnTable, 43 * IntPtr.Size), typeof(ShowOverlayFn));
                    var hideOverlay    = (HideOverlayFn)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(fnTable, 44 * IntPtr.Size), typeof(HideOverlayFn));
                    var setRaw         = (SetOverlayRawFn)Marshal.GetDelegateForFunctionPointer(Marshal.ReadIntPtr(fnTable, 63 * IntPtr.Size), typeof(SetOverlayRawFn));

                    ulong[] handles = new ulong[2];
                    if (createOverlay("pico.enhancements.calibhud.a", "PICO FBT Calibration HUD A", out handles[0]) != 0 || handles[0] == 0) return 0;
                    if (createOverlay("pico.enhancements.calibhud.b", "PICO FBT Calibration HUD B", out handles[1]) != 0 || handles[1] == 0) {
                        destroyOverlay(handles[0]);
                        return 0;
                    }
                    try {
                        var xformFront = new HmdMatrix34 {
                            m0 = 1f, m1 = 0f, m2 = 0f, m3 = 0f,
                            m4 = 0f, m5 = 1f, m6 = 0f, m7 = -0.05f,
                            m8 = 0f, m9 = 0f, m10 = 1f, m11 = -1.148f
                        };
                        var xformBack = new HmdMatrix34 {
                            m0 = 1f, m1 = 0f, m2 = 0f, m3 = 0f,
                            m4 = 0f, m5 = 1f, m6 = 0f, m7 = -0.05f,
                            m8 = 0f, m9 = 0f, m10 = 1f, m11 = -1.150f
                        };
                        for (int k = 0; k < 2; k++) {
                            setWidth(handles[k], 0.56f);
                            setAlpha(handles[k], 0.96f);
                            setTransform(handles[k], HmdDeviceIndex, ref xformBack);
                        }

                        byte[] rgba = new byte[WidthPx * HeightPx * 4];
                        GCHandle pinned = GCHandle.Alloc(rgba, GCHandleType.Pinned);
                        try {
                            using (var bmp = new Bitmap(WidthPx, HeightPx, PixelFormat.Format32bppArgb)) {
                                int activeIdx = -1; // -1 = hidden; 0 or 1 = currently visible overlay
                                string lastKey = "";
                                DateTime lastWriteSeen = DateTime.MinValue;
                                // Double-buffered ping-pong overlays: upload to hidden back overlay, show back FIRST,
                                // wait 1 compositor frame, then hide old front overlay -> ZERO 1-second flicker!
                                while (true) {
                                    if (Process.GetProcessesByName("vrserver").Length == 0) break;

                                    bool active = false;
                                    if (File.Exists(iniPath)) {
                                        var mtime = File.GetLastWriteTimeUtc(iniPath);
                                        bool fresh = (DateTime.UtcNow - mtime).TotalSeconds <= 4;
                                        if (fresh && (activeIdx >= 0 || mtime != lastWriteSeen)) {
                                            lastWriteSeen = mtime;
                                            Dictionary<string, string> st = null;
                                            try { st = Profile.Read(iniPath); }
                                            catch (IOException) { Thread.Sleep(25); continue; }

                                            string phase;
                                            if (st != null && st.TryGetValue("CalibHud/Phase", out phase) && !String.IsNullOrEmpty(phase) && phase != "idle") {
                                                active = true;
                                                int rem = 0, total = 10000;
                                                string remStr, totStr;
                                                if (st.TryGetValue("CalibHud/RemainingMs", out remStr)) int.TryParse(remStr, out rem);
                                                if (st.TryGetValue("CalibHud/TotalCountdownMs", out totStr)) int.TryParse(totStr, out total);

                                                int dispSec = Math.Max(1, (int)Math.Ceiling(rem / 1000.0));
                                                string renderKey = phase == "fired" ? "fired" : (phase + "|" + dispSec);
                                                if (renderKey != lastKey) {
                                                    lastKey = renderKey;
                                                    DrawCard(bmp, phase, rem, total);
                                                    var data = bmp.LockBits(new Rectangle(0, 0, WidthPx, HeightPx), ImageLockMode.ReadOnly, PixelFormat.Format32bppArgb);
                                                    try {
                                                        Marshal.Copy(data.Scan0, rgba, 0, rgba.Length);
                                                    } finally {
                                                        bmp.UnlockBits(data);
                                                    }
                                                    for (int i = 0; i < rgba.Length; i += 4) {
                                                        byte b = rgba[i];
                                                        rgba[i] = rgba[i + 2];
                                                        rgba[i + 2] = b;
                                                    }
                                                    int nextIdx = (activeIdx == 0) ? 1 : 0;
                                                    setRaw(handles[nextIdx], pinned.AddrOfPinnedObject(), (uint)WidthPx, (uint)HeightPx, 4);
                                                    setTransform(handles[nextIdx], HmdDeviceIndex, ref xformFront);
                                                    if (activeIdx >= 0) {
                                                        // Keep old overlay slightly behind while new texture finishes GPU upload
                                                        setTransform(handles[activeIdx], HmdDeviceIndex, ref xformBack);
                                                        Thread.Sleep(25);
                                                    }
                                                    showOverlay(handles[nextIdx]);
                                                    if (activeIdx >= 0) {
                                                        Thread.Sleep(25);
                                                        hideOverlay(handles[activeIdx]);
                                                    }
                                                    activeIdx = nextIdx;
                                                }
                                            }
                                        }
                                    }

                                    if (!active && activeIdx >= 0) {
                                        hideOverlay(handles[0]);
                                        hideOverlay(handles[1]);
                                        activeIdx = -1;
                                        lastKey = "";
                                    }
                                    Thread.Sleep(activeIdx >= 0 ? 40 : 60);
                                }
                                hideOverlay(handles[0]);
                                hideOverlay(handles[1]);
                            }
                        } finally {
                            pinned.Free();
                        }
                    } finally {
                        destroyOverlay(handles[0]);
                        destroyOverlay(handles[1]);
                    }
                } finally {
                    vrShut();
                }
            } catch (Exception ex) {
                Program.Log(ex);
            } finally {
                FreeLibrary(dll);
            }
            return 0;
        }
    }
}
