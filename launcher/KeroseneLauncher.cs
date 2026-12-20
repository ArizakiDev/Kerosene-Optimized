// Kerosene Launcher - installs and updates Kerosene Optimized (by ArizakiDev).
// One small Windows program, built with the C# compiler that ships with Windows (build_launcher.bat): no .NET to install.
// It lists the releases on GitHub, downloads the zip for your game layer, checks it against the release's SHA-256 list,
// unpacks it and runs the release's own install.bat on it. Nothing else is touched.
// The look follows the menu's own colours (Vice Violet on the banner's dark purple).
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Drawing.Drawing2D;
using System.Drawing.Text;
using System.IO;
using System.IO.Compression;
using System.IO.Pipes;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
using System.Web.Script.Serialization;
using System.Windows.Forms;

namespace KeroseneLauncher
{
    internal static class Program
    {
        [STAThread]
        private static void Main()
        {
            Application.EnableVisualStyles();
            Application.SetCompatibleTextRenderingDefault(false);
            Application.Run(new MainForm());
        }
    }

    internal static class Pal
    {
        public static readonly Color BgTop = Color.FromArgb(0x24, 0x12, 0x46);
        public static readonly Color BgBottom = Color.FromArgb(0x0F, 0x0A, 0x1C);
        public static readonly Color Panel = Color.FromArgb(0x16, 0x10, 0x26);
        public static readonly Color Card = Color.FromArgb(0x21, 0x19, 0x38);
        public static readonly Color Field = Color.FromArgb(0x1C, 0x15, 0x30);
        public static readonly Color Violet = Color.FromArgb(0xA6, 0x6B, 0xFF);
        public static readonly Color Pink = Color.FromArgb(0xFF, 0x5F, 0xA8);
        public static readonly Color Text = Color.FromArgb(0xF2, 0xEE, 0xFF);
        public static readonly Color Dim = Color.FromArgb(0x9C, 0x92, 0xB8);
        public static readonly Color Good = Color.FromArgb(0x3C, 0xF5, 0xBE);
        public static readonly Color Bad = Color.FromArgb(0xFF, 0x8A, 0x7A);
    }

    internal sealed class Hot
    {
        public Rectangle Rect;
        public Action Click;
        public bool Hover;
        public bool Enabled;
    }

    internal sealed class Layer
    {
        public string Name, Zip, Arg;
        public string[] Exes;
        public Layer(string name, string zip, string arg, params string[] exes) { Name = name; Zip = zip; Arg = arg; Exes = exes; }
    }

    internal sealed class Release
    {
        public string Tag = "", Name = "", Date = "";
        public Dictionary<string, string> Assets = new Dictionary<string, string>();
        public string Version { get { return Tag.TrimStart('v'); } }
    }

    internal sealed class Person
    {
        public string Login, Url, Avatar;
        public int Count;
    }

    // Discord Rich Presence over Discord's local named pipe (discord-ipc-0..9). Needs an application ID (launcher.ini).
    internal sealed class Rpc
    {
        NamedPipeClientStream pipe;
        string id;
        readonly object gate = new object();
        readonly long start = (long)(DateTime.UtcNow - new DateTime(1970, 1, 1)).TotalSeconds;

        public void Set(string clientId, string details, string state)
        {
            ThreadPool.QueueUserWorkItem(_ =>
            {
                lock (gate)
                {
                    try
                    {
                        if (pipe == null || !pipe.IsConnected || id != clientId) { CloseNow(); if (!Connect(clientId)) return; }
                        var act = new Dictionary<string, object>();
                        act["details"] = details;
                        act["state"] = state;
                        act["timestamps"] = new Dictionary<string, object> { { "start", start } };
                        var args = new Dictionary<string, object> { { "pid", Process.GetCurrentProcess().Id }, { "activity", act } };
                        var msg = new Dictionary<string, object> { { "cmd", "SET_ACTIVITY" }, { "args", args }, { "nonce", Guid.NewGuid().ToString() } };
                        Send(1, new JavaScriptSerializer().Serialize(msg));
                        ReadFrame();
                    }
                    catch { CloseNow(); }
                }
            });
        }

        bool Connect(string clientId)
        {
            for (int i = 0; i < 10; ++i)
            {
                try
                {
                    var p = new NamedPipeClientStream(".", "discord-ipc-" + i, PipeDirection.InOut, PipeOptions.None);
                    p.Connect(250);
                    pipe = p;
                    id = clientId;
                    Send(0, "{\"v\":1,\"client_id\":\"" + clientId + "\"}");
                    ReadFrame();
                    return true;
                }
                catch { CloseNow(); }
            }
            return false;
        }

        void Send(int op, string json)
        {
            byte[] body = Encoding.UTF8.GetBytes(json);
            byte[] head = new byte[8];
            BitConverter.GetBytes(op).CopyTo(head, 0);
            BitConverter.GetBytes(body.Length).CopyTo(head, 4);
            pipe.Write(head, 0, 8);
            pipe.Write(body, 0, body.Length);
            pipe.Flush();
        }

        void ReadFrame()
        {
            byte[] head = new byte[8];
            ReadAll(head);
            int len = BitConverter.ToInt32(head, 4);
            if (len < 0 || len > 65536) throw new IOException("bad frame");
            ReadAll(new byte[len]);
        }

        void ReadAll(byte[] buf)
        {
            int got = 0;
            while (got < buf.Length)
            {
                int n = pipe.Read(buf, got, buf.Length - got);
                if (n <= 0) throw new IOException("closed");
                got += n;
            }
        }

        void CloseNow()
        {
            try { if (pipe != null) pipe.Dispose(); } catch { }
            pipe = null;
        }

        public void Close() { lock (gate) CloseNow(); }
    }

    internal enum PageId { Home, Releases, Settings, About }

    internal sealed class MainForm : Form
    {
        const string Repo = "ArizakiDev/Kerosene-Optimized";
        const string Upstream = "ACDevkit/Kerosene";
        const int W = 900, H = 600;

        static readonly Layer[] Layers = {
            new Layer("larp", "larp", "", "larp.exe"),
            new Layer("Vodka", "larp", "", "vodka.exe", "vodka-launcher.exe"),
            new Layer("vodka-rdna", "larp", "", "vodka-rdna.exe"),
            new Layer("Nerr", "larp", "", "nerr.exe"),
            new Layer("MiniXS", "larp", "minixs", "minixs.exe"),
            new Layer("SHADDER", "larp", "", "shadder.exe"),
            new Layer("bandaid", "larp", "", "bandaid.exe", "bandaid-launcher.exe"),
            new Layer("larp-more-better", "larp", "", "larp-launcher.exe"),
            new Layer("larp-amd", "larp", "", "larp-amd.exe"),
            new Layer("LarpCity", "larp", "", "larpcity.exe"),
            new Layer("VIctory", "victory-darner", "victory", "victory.exe"),
            new Layer("foxhound", "victory-darner", "victory", "foxhound.exe"),
            new Layer("Ocean Drive", "victory-darner", "victory", "oceandrive.exe"),
            new Layer("darner", "victory-darner", "darner", "darner.exe")
        };

        readonly List<Hot> hots = new List<Hot>();
        readonly TextBox log = new TextBox();
        readonly string fontName;

        PageId page = PageId.Home;
        int layerIndex = 0;
        string folder = "";
        string folderNote = "";
        bool folderOk = true;

        string installed = null;
        List<Release> releases = null;
        Release selected = null;
        string status = "Checking GitHub...";
        Color statusColour = Pal.Dim;
        string releaseError = null;

        List<Person> people = null;
        readonly Dictionary<string, Image> avatars = new Dictionary<string, Image>();
        string peopleError = null;
        bool peopleLoading;

        int relScroll, aboutScroll;
        bool modal, modalDone, modalOk;
        int progress = -1;
        string modalTitle = "", modalLine = "";
        volatile bool busy;
        bool autoDone;

        bool optCheckStart = true, optAutoInstall = false, optCloseAfter = false, optName = true, optDiscord = true, optXmas = true;
        string discordId = "";
        static string lang = "en";
        int noteKind; string noteA = "", noteB = "";
        int setScroll;
        readonly Rpc rpc = new Rpc();
        readonly System.Windows.Forms.Timer tick = new System.Windows.Forms.Timer();
        float[][] flakes;   // x, y, size, speed, phase
        readonly Random rnd = new Random();
        float clock;

        Point dragFrom;
        bool dragging;

        public MainForm()
        {
            fontName = PickFont();
            Text = "Kerosene Launcher";
            ClientSize = new Size(W, H);
            FormBorderStyle = FormBorderStyle.None;
            StartPosition = FormStartPosition.CenterScreen;
            BackColor = Pal.Panel;
            SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.UserPaint | ControlStyles.OptimizedDoubleBuffer | ControlStyles.ResizeRedraw, true);
            Font = new Font(fontName, 9f);
            using (var p = Round(new Rectangle(0, 0, W, H), 30)) Region = new Region(p);

            log.BorderStyle = BorderStyle.None;
            log.BackColor = Pal.Field;
            log.ForeColor = Pal.Dim;
            log.Font = new Font("Consolas", 8.5f);
            log.Multiline = true;
            log.ReadOnly = true;
            log.ScrollBars = ScrollBars.None;
            log.SetBounds(268, 240, 364, 138);
            log.Visible = false;
            Controls.Add(log);

            flakes = new float[70][];
            for (int i = 0; i < flakes.Length; ++i) flakes[i] = new float[] { rnd.Next(W), rnd.Next(H), 1.5f + (float)rnd.NextDouble() * 2.5f, 14 + (float)rnd.NextDouble() * 26, (float)rnd.NextDouble() * 6.28f };
            tick.Interval = 50;
            tick.Tick += (s, e) => { if (optXmas && WindowState != FormWindowState.Minimized) { Step(0.05f); Invalidate(); } };
            tick.Start();
            FormClosed += (s, e) => rpc.Close();

            LoadSettings();
            Load += (s, e) => { ShowInstalled(); StartUp(); Presence(); };
        }

        static string PickFont()
        {
            using (var fc = new InstalledFontCollection())
            {
                foreach (string want in new[] { "Segoe UI Variable Display", "Segoe UI Variable Text", "Segoe UI" })
                    foreach (var f in fc.Families) if (f.Name == want) return want;
            }
            return "Tahoma";
        }

        static bool HasFont(string name)
        {
            using (var fc = new InstalledFontCollection())
                foreach (var f in fc.Families) if (f.Name == name) return true;
            return false;
        }

        Font F(float size, FontStyle style) { return new Font(fontName, size, style); }
        Font F(float size) { return new Font(fontName, size); }
        static Font Icons(float size) { return new Font("Segoe MDL2 Assets", size); }

        static string DataDir() { return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Kerosene"); }
        static string IniPath() { return Path.Combine(DataDir(), "launcher.ini"); }

        void LoadSettings()
        {
            try
            {
                if (!File.Exists(IniPath())) return;
                foreach (string line in File.ReadAllLines(IniPath()))
                {
                    int eq = line.IndexOf('=');
                    if (eq < 1) continue;
                    string k = line.Substring(0, eq).Trim(), v = line.Substring(eq + 1).Trim();
                    switch (k)
                    {
                        case "check_on_start": optCheckStart = v != "0"; break;
                        case "auto_install": optAutoInstall = v == "1"; break;
                        case "close_after_install": optCloseAfter = v == "1"; break;
                        case "show_name": optName = v != "0"; break;
                        case "language": lang = v; break;
                        case "discord": optDiscord = v != "0"; break;
                        case "discord_client_id": discordId = v; break;
                        case "christmas": optXmas = v != "0"; break;
                        case "layer": for (int i = 0; i < Layers.Length; ++i) if (Layers[i].Name == v) layerIndex = i; break;
                        case "folder": if (v.Length > 0 && Directory.Exists(v)) folder = v; break;
                    }
                }
                CheckFolder();
            }
            catch { }
        }

        void SaveSettings()
        {
            try
            {
                Directory.CreateDirectory(DataDir());
                File.WriteAllText(IniPath(),
                    "check_on_start=" + (optCheckStart ? 1 : 0) + "\r\nauto_install=" + (optAutoInstall ? 1 : 0) +
                    "\r\nclose_after_install=" + (optCloseAfter ? 1 : 0) + "\r\nshow_name=" + (optName ? 1 : 0) + "\r\nlanguage=" + lang + "\r\ndiscord=" + (optDiscord ? 1 : 0) + "\r\ndiscord_client_id=" + discordId + "\r\nchristmas=" + (optXmas ? 1 : 0) +
                    "\r\nlayer=" + Layers[layerIndex].Name + "\r\nfolder=" + folder + "\r\n");
            }
            catch { }
        }

        // ---- drawing helpers ----

        static GraphicsPath Round(Rectangle r, int radius)
        {
            var p = new GraphicsPath();
            int d = radius * 2;
            p.AddArc(r.X, r.Y, d, d, 180, 90);
            p.AddArc(r.Right - d, r.Y, d, d, 270, 90);
            p.AddArc(r.Right - d, r.Bottom - d, d, d, 0, 90);
            p.AddArc(r.X, r.Bottom - d, d, d, 90, 90);
            p.CloseFigure();
            return p;
        }

        static void Fill(Graphics g, Rectangle r, int radius, Color c)
        {
            using (var p = Round(r, radius)) using (var b = new SolidBrush(c)) g.FillPath(b, p);
        }

        static void FillGrad(Graphics g, Rectangle r, int radius, Color a, Color b, float angle)
        {
            using (var p = Round(r, radius)) using (var br = new LinearGradientBrush(r, a, b, angle)) g.FillPath(br, p);
        }

        static void Str(Graphics g, string s, Font f, Color c, float x, float y)
        {
            s = T(s);
            using (var b = new SolidBrush(c)) g.DrawString(s, f, b, x, y);
        }

        static void StrIn(Graphics g, string s, Font f, Color c, Rectangle r, StringAlignment h, StringAlignment v)
        {
            s = T(s);
            using (var b = new SolidBrush(c))
            using (var sf = new StringFormat { Alignment = h, LineAlignment = v, Trimming = StringTrimming.EllipsisCharacter, FormatFlags = StringFormatFlags.NoWrap })
                g.DrawString(s, f, b, r, sf);
        }

        static void StrWrap(Graphics g, string s, Font f, Color c, Rectangle r)
        {
            s = T(s);
            using (var b = new SolidBrush(c)) g.DrawString(s, f, b, r);
        }

        Hot Reg(Rectangle r, Action click, bool enabled)
        {
            var h = new Hot { Rect = r, Click = click, Enabled = enabled };
            h.Hover = r.Contains(PointToClient(Cursor.Position));
            hots.Add(h);
            return h;
        }

        void Pill(Graphics g, Rectangle r, string text, string glyph, bool primary, bool enabled, Action click)
        {
            Hot h = Reg(r, click, enabled);
            if (primary)
            {
                Color a = enabled ? Pal.Violet : Color.FromArgb(70, 60, 100), b = enabled ? Pal.Pink : Color.FromArgb(70, 60, 100);
                if (h.Hover && enabled) { a = ControlPaint.Light(a, 0.2f); b = ControlPaint.Light(b, 0.2f); }
                FillGrad(g, r, r.Height / 2, a, b, 0f);
            }
            else Fill(g, r, r.Height / 2, h.Hover && enabled ? Color.FromArgb(0x33, 0x28, 0x55) : Pal.Card);
            Color tc = enabled ? Color.White : Pal.Dim;
            using (var f = F(10.5f, FontStyle.Bold))
            {
                if (glyph == null) StrIn(g, text, f, tc, r, StringAlignment.Center, StringAlignment.Center);
                else
                {
                    StrIn(g, text, f, tc, new Rectangle(r.X + 50, r.Y, r.Width - 62, r.Height), StringAlignment.Center, StringAlignment.Center);
                    using (var ic = Icons(12f)) StrIn(g, glyph, ic, tc, new Rectangle(r.X + 16, r.Y, 28, r.Height), StringAlignment.Center, StringAlignment.Center);
                }
            }
        }

        static void Switch(Graphics g, Rectangle r, bool on, bool enabled)
        {
            FillGrad(g, r, r.Height / 2, on && enabled ? Pal.Violet : Pal.Field, on && enabled ? Pal.Pink : Pal.Field, 0f);
            int d = r.Height - 8;
            int x = on ? r.Right - d - 4 : r.X + 4;
            using (var b = new SolidBrush(enabled ? Color.White : Pal.Dim)) g.FillEllipse(b, x, r.Y + 4, d, d);
        }

        // ---- painting ----

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TextRenderingHint = TextRenderingHint.ClearTypeGridFit;
            hots.Clear();

            var all = new Rectangle(0, 0, W, H);
            using (var bg = new LinearGradientBrush(all, Pal.BgTop, Pal.BgBottom, 60f)) g.FillRectangle(bg, all);
            using (var pen = new Pen(Color.FromArgb(110, 0xA6, 0x6B, 0xFF), 2f)) using (var p = Round(new Rectangle(1, 1, W - 3, H - 3), 29)) g.DrawPath(pen, p);

            Sidebar(g);
            Header(g);
            if (optXmas) Xmas(g);
            switch (page)
            {
                case PageId.Home: Home(g); break;
                case PageId.Releases: ReleasesPage(g); break;
                case PageId.Settings: SettingsPage(g); break;
                case PageId.About: AboutPage(g); break;
            }
            if (modal) Modal(g);
        }

        void SideItem(Graphics g, int y, PageId id, string glyph, string label)
        {
            var r = new Rectangle(12, y, 150, 52);
            Hot h = Reg(r, () => { page = id; Invalidate(); if (id == PageId.About) LoadPeople(); if (id == PageId.Releases && releases == null) FetchReleases(); }, true);
            bool sel = page == id;
            if (sel || h.Hover) Fill(g, new Rectangle(26, y + 6, 122, 40), 20, Color.FromArgb(sel ? 70 : 40, 255, 255, 255));
            using (var ic = Icons(15f)) StrIn(g, glyph, ic, Color.White, new Rectangle(36, y, 30, 52), StringAlignment.Center, StringAlignment.Center);
            using (var f = F(10f, FontStyle.Bold)) StrIn(g, label, f, Color.White, new Rectangle(72, y, 80, 52), StringAlignment.Near, StringAlignment.Center);
        }

        void Sidebar(Graphics g)
        {
            var side = new Rectangle(12, 12, 150, H - 24);
            FillGrad(g, side, 26, Pal.Violet, Pal.Pink, 70f);
            using (var f = F(15f, FontStyle.Bold)) StrIn(g, "KEROSENE", f, Color.White, new Rectangle(12, 32, 150, 34), StringAlignment.Center, StringAlignment.Center);
            using (var f = F(8f)) StrIn(g, "Optimized", f, Color.FromArgb(225, 255, 255, 255), new Rectangle(12, 60, 150, 18), StringAlignment.Center, StringAlignment.Center);
            SideItem(g, 100, PageId.Home, "\uE80F", "Home");
            SideItem(g, 160, PageId.Releases, "\uE896", "Releases");
            SideItem(g, 220, PageId.Settings, "\uE713", "Settings");
            SideItem(g, 280, PageId.About, "\uE946", "About");
            using (var f = new Font(HasFont("Segoe Script") ? "Segoe Script" : fontName, 12f, FontStyle.Bold)) StrIn(g, "by ArizakiDev", f, Color.White, new Rectangle(4, H - 70, 166, 44), StringAlignment.Center, StringAlignment.Center);
        }

        void Header(Graphics g)
        {
            string title = page == PageId.Home ? (optName ? T("Hi, ") + Environment.UserName : T("Welcome")) :
                page == PageId.Releases ? "Releases" : page == PageId.Settings ? "Settings" : "About";
            string sub = page == PageId.Home ? "Install and update Kerosene from one place." :
                page == PageId.Releases ? "Every release on GitHub. Pick the one you want." :
                page == PageId.Settings ? "How the launcher behaves." : "Who made Kerosene, and where it comes from.";
            using (var f = F(21f, FontStyle.Bold)) Str(g, title, f, Pal.Text, 184, 24);
            using (var f = F(9.5f)) Str(g, sub, f, Pal.Dim, 187, 66);
            var close = new Rectangle(W - 66, 28, 28, 28);
            var min = new Rectangle(W - 102, 28, 28, 28);
            Hot hc = Reg(close, () => Close(), !modal || modalDone);
            Hot hm = Reg(min, () => WindowState = FormWindowState.Minimized, true);
            using (var ic = Icons(10f))
            {
                StrIn(g, "\uE921", ic, hm.Hover ? Color.White : Pal.Dim, min, StringAlignment.Center, StringAlignment.Center);
                StrIn(g, "\uE8BB", ic, hc.Hover ? Pal.Pink : Pal.Dim, close, StringAlignment.Center, StringAlignment.Center);
            }
        }

        // ---- Home ----

        Release Target() { return selected != null ? selected : (releases != null && releases.Count > 0 ? releases[0] : null); }

        void Home(Graphics g)
        {
            Release t = Target();
            FillGrad(g, new Rectangle(184, 100, 200, 112), 18, Pal.Violet, Pal.Pink, 60f);
            using (var f = F(10f, FontStyle.Bold)) Str(g, "Installed", f, Color.White, 200, 112);
            using (var f = F(19f, FontStyle.Bold)) StrIn(g, installed != null ? installed.Replace("-alpha", "") : "none", f, Color.White, new Rectangle(198, 140, 180, 40), StringAlignment.Near, StringAlignment.Center);
            using (var f = F(8.5f)) Str(g, installed != null ? "on this PC" : "nothing found yet", f, Color.FromArgb(230, 255, 255, 255), 200, 184);

            Fill(g, new Rectangle(398, 100, 200, 112), 18, Pal.Card);
            using (var f = F(10f, FontStyle.Bold)) Str(g, selected != null ? "Chosen release" : "Latest release", f, Pal.Text, 414, 112);
            using (var f = F(19f, FontStyle.Bold)) StrIn(g, t != null ? t.Version.Replace("-alpha", "") : "...", f, Pal.Violet, new Rectangle(412, 140, 180, 40), StringAlignment.Near, StringAlignment.Center);
            using (var f = F(8.5f)) Str(g, selected != null ? "from the Releases page" : "alpha, on GitHub", f, Pal.Dim, 414, 184);

            Fill(g, new Rectangle(612, 100, 254, 112), 18, Pal.Card);
            using (var f = F(10f, FontStyle.Bold)) Str(g, "Status", f, Pal.Text, 628, 112);
            StrWrap(g, status, Font, statusColour, new Rectangle(626, 138, 226, 64));

            using (var f = F(12f, FontStyle.Bold)) Str(g, "Game layer", f, Pal.Text, 184, 228);
            using (var f = F(8.5f)) Str(g, "Pick the one you start the game with", f, Pal.Dim, 186, 252);
            bool vic = Layers[layerIndex].Zip != "larp";
            Tile(g, new Rectangle(184, 278, 338, 96), !vic, "larp release", "larp (CNF), GIMZZY's build, LarpCity, larp-amd, larp-more-better, Nerr, Vodka, vodka-rdna, MiniXS, bandaid, SHADDER", () => { layerIndex = 0; if (folder.Length > 0) CheckFolder(); SaveSettings(); Invalidate(); });
            Tile(g, new Rectangle(530, 278, 336, 96), vic, "VIctory release", "VIctory, foxhound, Ocean Drive, darner", () => { layerIndex = 10; if (folder.Length > 0) CheckFolder(); SaveSettings(); Invalidate(); });
            int y = 374;
            y += 16;
            using (var f = F(12f, FontStyle.Bold)) Str(g, "Game folder", f, Pal.Text, 184, y);
            y += 28;
            Pill(g, new Rectangle(184, y, 120, 36), "Browse", null, false, !busy, Browse);
            if (folder.Length > 0)
            {
                Color c = folderOk ? Pal.Good : Pal.Bad;
                using (var ic = Icons(12f)) StrIn(g, folderOk ? "\uE73E" : "\uE711", ic, c, new Rectangle(318, y, 24, 36), StringAlignment.Center, StringAlignment.Center);
                using (var f = F(9f)) StrIn(g, FolderText(), f, c, new Rectangle(346, y, 480, 36), StringAlignment.Near, StringAlignment.Center);
                var clear = new Rectangle(836, y + 6, 24, 24);
                Hot hc = Reg(clear, () => { folder = ""; noteKind = 0; folderOk = true; SaveSettings(); Invalidate(); }, true);
                using (var ic = Icons(9f)) StrIn(g, "\uE8BB", ic, hc.Hover ? Pal.Pink : Pal.Dim, clear, StringAlignment.Center, StringAlignment.Center);
            }
            else
                using (var f = F(9f)) StrIn(g, "Not chosen: the installer will look for the game by itself.", f, Pal.Dim, new Rectangle(318, y, 520, 36), StringAlignment.Near, StringAlignment.Center);

            y += 52;
            bool can = !busy && Target() != null && folderOk;
            bool same = t != null && installed != null && string.Equals(installed, t.Version, StringComparison.OrdinalIgnoreCase);
            Pill(g, new Rectangle(184, y, 230, 48), same ? "Reinstall" : "Install / Update", "\uE896", true, can, () => StartInstall(Target()));
            Pill(g, new Rectangle(428, y, 140, 48), "Check again", null, false, !busy, () => { selected = null; FetchReleases(); });
        }

        void Tile(Graphics g, Rectangle r, bool on, string title, string sub, Action click)
        {
            Hot h = Reg(r, click, true);
            if (on) FillGrad(g, r, 18, Pal.Violet, Pal.Pink, 30f);
            else Fill(g, r, 18, h.Hover ? Color.FromArgb(0x2B, 0x20, 0x4A) : Pal.Card);
            using (var f = F(12.5f, FontStyle.Bold)) Str(g, title, f, on ? Color.White : Pal.Text, r.X + 18, r.Y + 12);
            using (var f = F(8.5f)) StrWrap(g, sub, f, on ? Color.FromArgb(235, 255, 255, 255) : Pal.Dim, new Rectangle(r.X + 18, r.Y + 40, r.Width - 36, r.Height - 44));
            // a round check, filled when this release is the chosen one
            var c = new Rectangle(r.Right - 44, r.Y + 12, 26, 26);
            if (on)
            {
                using (var b = new SolidBrush(Color.White)) g.FillEllipse(b, c);
                using (var ic = Icons(10f)) StrIn(g, "\uE73E", ic, Pal.Violet, c, StringAlignment.Center, StringAlignment.Center);
            }
            else using (var pen = new Pen(Pal.Dim, 1.6f)) g.DrawEllipse(pen, c);
        }

        string FolderText()
        {
            switch (noteKind)
            {
                case 1: return T("Found ") + noteA + "   " + T("Release: ") + noteB;
                case 2: return T("This folder doesn't exist.");
                case 3: return T("This folder fits another release: ") + noteB;
                case 4: return T("A mods folder is here: the installer will use it.");
                case 5: return T("No game found here. Pick the folder you start the game from.");
            }
            return "";
        }

        // ---- languages ----

        static readonly string[] LangCodes = { "en", "fr", "es", "de", "pt" };
        static readonly string[] LangNames = { "English", "Fran\u00e7ais", "Espa\u00f1ol", "Deutsch", "Portugu\u00eas" };

        // English, French, Spanish, German, Portuguese. A key that ends in a space is a prefix (the rest, a version or a name, is kept).
        static readonly string[][] Words = {
            new[] { "Home", "Accueil", "Inicio", "Start", "In\u00edcio" },
            new[] { "Releases", "Versions", "Versiones", "Versionen", "Vers\u00f5es" },
            new[] { "Settings", "Param\u00e8tres", "Ajustes", "Einstellungen", "Configura\u00e7\u00f5es" },
            new[] { "About", "\u00c0 propos", "Acerca de", "\u00dcber", "Sobre" },
            new[] { "Welcome", "Bienvenue", "Bienvenido", "Willkommen", "Bem-vindo" },
            new[] { "Hi, ", "Salut, ", "Hola, ", "Hallo, ", "Ol\u00e1, " },
            new[] { "Install and update Kerosene from one place.", "Installe et mets \u00e0 jour Kerosene au m\u00eame endroit.", "Instala y actualiza Kerosene desde un solo lugar.", "Kerosene an einem Ort installieren und aktualisieren.", "Instale e atualize o Kerosene em um s\u00f3 lugar." },
            new[] { "Every release on GitHub. Pick the one you want.", "Toutes les versions de GitHub. Choisis celle que tu veux.", "Todas las versiones de GitHub. Elige la que quieras.", "Alle Versionen auf GitHub. W\u00e4hle eine aus.", "Todas as vers\u00f5es do GitHub. Escolha a que quiser." },
            new[] { "How the launcher behaves.", "Le comportement du launcher.", "C\u00f3mo se comporta el launcher.", "Wie sich der Launcher verh\u00e4lt.", "Como o launcher se comporta." },
            new[] { "Who made Kerosene, and where it comes from.", "Qui a fait Kerosene, et d'o\u00f9 il vient.", "Qui\u00e9n hizo Kerosene y de d\u00f3nde viene.", "Wer Kerosene gemacht hat und woher es kommt.", "Quem fez o Kerosene e de onde ele vem." },
            new[] { "Installed", "Install\u00e9", "Instalado", "Installiert", "Instalado" },
            new[] { "none", "aucune", "ninguna", "keine", "nenhuma" },
            new[] { "on this PC", "sur ce PC", "en este PC", "auf diesem PC", "neste PC" },
            new[] { "nothing found yet", "rien trouv\u00e9", "nada encontrado", "noch nichts gefunden", "nada encontrado" },
            new[] { "Chosen release", "Version choisie", "Versi\u00f3n elegida", "Gew\u00e4hlte Version", "Vers\u00e3o escolhida" },
            new[] { "Latest release", "Derni\u00e8re version", "\u00daltima versi\u00f3n", "Neueste Version", "\u00daltima vers\u00e3o" },
            new[] { "from the Releases page", "depuis la page Versions", "desde la p\u00e1gina Versiones", "von der Seite Versionen", "da p\u00e1gina Vers\u00f5es" },
            new[] { "alpha, on GitHub", "alpha, sur GitHub", "alfa, en GitHub", "Alpha, auf GitHub", "alfa, no GitHub" },
            new[] { "Status", "\u00c9tat", "Estado", "Status", "Status" },
            new[] { "Checking GitHub...", "V\u00e9rification sur GitHub...", "Comprobando GitHub...", "GitHub wird gepr\u00fcft...", "Verificando o GitHub..." },
            new[] { "You are up to date.", "Tu es \u00e0 jour.", "Est\u00e1s al d\u00eda.", "Du bist auf dem neuesten Stand.", "Voc\u00ea est\u00e1 atualizado." },
            new[] { "Ready to install.", "Pr\u00eat \u00e0 installer.", "Listo para instalar.", "Bereit zur Installation.", "Pronto para instalar." },
            new[] { "Not checked yet. Press Check again.", "Pas encore v\u00e9rifi\u00e9. Appuie sur V\u00e9rifier.", "A\u00fan sin comprobar. Pulsa Comprobar.", "Noch nicht gepr\u00fcft. Dr\u00fccke Erneut pr\u00fcfen.", "Ainda n\u00e3o verificado. Toque em Verificar." },
            new[] { "A newer release is out: ", "Une version plus r\u00e9cente est sortie : ", "Hay una versi\u00f3n m\u00e1s nueva: ", "Eine neuere Version ist da: ", "H\u00e1 uma vers\u00e3o mais nova: " },
            new[] { "Can't reach GitHub: ", "GitHub est injoignable : ", "No se puede llegar a GitHub: ", "GitHub nicht erreichbar: ", "N\u00e3o foi poss\u00edvel acessar o GitHub: " },
            new[] { "Game layer", "Version du jeu", "Capa del juego", "Spielebene", "Camada do jogo" },
            new[] { "Pick the one you start the game with", "Choisis celle avec laquelle tu lances le jeu", "Elige con la que inicias el juego", "W\u00e4hle die, mit der du das Spiel startest", "Escolha a que voc\u00ea usa para iniciar o jogo" },
            new[] { "larp release", "version larp", "versi\u00f3n larp", "larp-Version", "vers\u00e3o larp" },
            new[] { "VIctory release", "version VIctory", "versi\u00f3n VIctory", "VIctory-Version", "vers\u00e3o VIctory" },
            new[] { "Game folder", "Dossier du jeu", "Carpeta del juego", "Spielordner", "Pasta do jogo" },
            new[] { "Browse", "Parcourir", "Examinar", "Durchsuchen", "Procurar" },
            new[] { "Not chosen: the installer will look for the game by itself.", "Non choisi : l'installeur cherchera le jeu tout seul.", "Sin elegir: el instalador buscar\u00e1 el juego solo.", "Nicht gew\u00e4hlt: Der Installer sucht das Spiel selbst.", "N\u00e3o escolhida: o instalador procura o jogo sozinho." },
            new[] { "Install / Update", "Installer / Mettre \u00e0 jour", "Instalar / Actualizar", "Installieren / Aktualisieren", "Instalar / Atualizar" },
            new[] { "Reinstall", "R\u00e9installer", "Reinstalar", "Neu installieren", "Reinstalar" },
            new[] { "Check again", "V\u00e9rifier", "Comprobar", "Erneut pr\u00fcfen", "Verificar" },
            new[] { "Install", "Installer", "Instalar", "Installieren", "Instalar" },
            new[] { "latest", "derni\u00e8re", "\u00faltima", "neueste", "\u00faltima" },
            new[] { "Try again", "R\u00e9essayer", "Reintentar", "Nochmal versuchen", "Tentar de novo" },
            new[] { "Loading the releases...", "Chargement des versions...", "Cargando las versiones...", "Versionen werden geladen...", "Carregando as vers\u00f5es..." },
            new[] { "Loading the contributors...", "Chargement des contributeurs...", "Cargando los colaboradores...", "Mitwirkende werden geladen...", "Carregando os colaboradores..." },
            new[] { "Found ", "Trouv\u00e9 ", "Encontrado ", "Gefunden ", "Encontrado " },
            new[] { "Release: ", "Version : ", "Versi\u00f3n: ", "Version: ", "Vers\u00e3o: " },
            new[] { "This folder doesn't exist.", "Ce dossier n'existe pas.", "Esta carpeta no existe.", "Dieser Ordner existiert nicht.", "Esta pasta n\u00e3o existe." },
            new[] { "This folder fits another release: ", "Ce dossier correspond \u00e0 une autre version : ", "Esta carpeta es de otra versi\u00f3n: ", "Dieser Ordner passt zu einer anderen Version: ", "Esta pasta \u00e9 de outra vers\u00e3o: " },
            new[] { "A mods folder is here: the installer will use it.", "Un dossier mods est l\u00e0 : l'installeur l'utilisera.", "Hay una carpeta mods: el instalador la usar\u00e1.", "Ein mods-Ordner ist da: der Installer nutzt ihn.", "H\u00e1 uma pasta mods: o instalador vai us\u00e1-la." },
            new[] { "No game found here. Pick the folder you start the game from.", "Aucun jeu ici. Choisis le dossier depuis lequel tu lances le jeu.", "No hay juego aqu\u00ed. Elige la carpeta desde la que inicias el juego.", "Hier ist kein Spiel. W\u00e4hle den Ordner, aus dem du das Spiel startest.", "Nenhum jogo aqui. Escolha a pasta de onde voc\u00ea inicia o jogo." },
            new[] { "Check for updates when the launcher starts", "Chercher les mises \u00e0 jour au d\u00e9marrage du launcher", "Buscar actualizaciones al iniciar el launcher", "Beim Start nach Updates suchen", "Procurar atualiza\u00e7\u00f5es ao iniciar o launcher" },
            new[] { "Looks at GitHub once, at the start. Off: only Check again does.", "Regarde GitHub une fois, au d\u00e9marrage. D\u00e9sactiv\u00e9 : seul V\u00e9rifier le fait.", "Mira GitHub una vez al inicio. Desactivado: solo Comprobar.", "Schaut einmal beim Start auf GitHub. Aus: nur Erneut pr\u00fcfen.", "Olha o GitHub uma vez ao iniciar. Desligado: s\u00f3 Verificar." },
            new[] { "Install updates automatically", "Installer les mises \u00e0 jour automatiquement", "Instalar actualizaciones autom\u00e1ticamente", "Updates automatisch installieren", "Instalar atualiza\u00e7\u00f5es automaticamente" },
            new[] { "Installs a newer release found at start, with your saved release and folder.", "Installe une version plus r\u00e9cente trouv\u00e9e au d\u00e9marrage, avec ta version et ton dossier.", "Instala una versi\u00f3n nueva hallada al inicio, con tu versi\u00f3n y carpeta.", "Installiert eine neuere Version vom Start, mit deiner Version und deinem Ordner.", "Instala uma vers\u00e3o nova achada ao iniciar, com sua vers\u00e3o e pasta." },
            new[] { "Close the launcher after installing", "Fermer le launcher apr\u00e8s l'installation", "Cerrar el launcher tras instalar", "Launcher nach der Installation schlie\u00dfen", "Fechar o launcher depois de instalar" },
            new[] { "Handy when you start the game right after.", "Pratique si tu lances le jeu juste apr\u00e8s.", "\u00datil si inicias el juego justo despu\u00e9s.", "Praktisch, wenn du gleich danach spielst.", "\u00datil se voc\u00ea inicia o jogo logo depois." },
            new[] { "Greet me by my Windows name", "Me saluer avec mon nom Windows", "Saludarme con mi nombre de Windows", "Mich mit meinem Windows-Namen begr\u00fc\u00dfen", "Me cumprimentar com meu nome do Windows" },
            new[] { "Home says Hi with the name of your Windows account. Off: just Welcome.", "L'accueil dit Salut avec le nom de ton compte Windows. D\u00e9sactiv\u00e9 : juste Bienvenue.", "Inicio saluda con el nombre de tu cuenta de Windows. Desactivado: solo Bienvenido.", "Start gr\u00fc\u00dft mit dem Namen deines Windows-Kontos. Aus: nur Willkommen.", "O In\u00edcio cumprimenta com o nome da conta do Windows. Desligado: s\u00f3 Bem-vindo." },
            new[] { "Kerosene's own update check in game", "V\u00e9rification de mise \u00e0 jour de Kerosene en jeu", "Comprobaci\u00f3n de actualizaci\u00f3n de Kerosene en el juego", "Kerosenes eigene Update-Pr\u00fcfung im Spiel", "Verifica\u00e7\u00e3o de atualiza\u00e7\u00e3o do Kerosene no jogo" },
            new[] { "The note in the game when a new release is out. Written to settings.ini of each install.", "La note en jeu quand une version sort. \u00c9crit dans settings.ini de chaque installation.", "El aviso en el juego cuando sale una versi\u00f3n. Se escribe en settings.ini de cada instalaci\u00f3n.", "Der Hinweis im Spiel bei neuer Version. Steht in settings.ini jeder Installation.", "O aviso no jogo quando sai uma vers\u00e3o. Gravado no settings.ini de cada instala\u00e7\u00e3o." },
            new[] { "Install Kerosene first: this changes its settings.ini.", "Installe d'abord Kerosene : cela modifie son settings.ini.", "Instala Kerosene primero: esto cambia su settings.ini.", "Installiere zuerst Kerosene: das \u00e4ndert dessen settings.ini.", "Instale o Kerosene primeiro: isso muda o settings.ini." },
            new[] { "Discord Rich Presence", "Discord Rich Presence", "Discord Rich Presence", "Discord Rich Presence", "Discord Rich Presence" },
            new[] { "Shows on your Discord profile that you use Kerosene.", "Montre sur ton profil Discord que tu utilises Kerosene.", "Muestra en tu perfil de Discord que usas Kerosene.", "Zeigt in deinem Discord-Profil, dass du Kerosene nutzt.", "Mostra no seu perfil do Discord que voc\u00ea usa o Kerosene." },
            new[] { "Needs a Discord application ID: put discord_client_id=... in launcher.ini.", "Il faut un ID d'application Discord : mets discord_client_id=... dans launcher.ini.", "Necesita un ID de aplicaci\u00f3n de Discord: pon discord_client_id=... en launcher.ini.", "Braucht eine Discord-Anwendungs-ID: discord_client_id=... in launcher.ini.", "Precisa de um ID de aplicativo do Discord: p\u00f5e discord_client_id=... no launcher.ini." },
            new[] { "Christmas decorations", "D\u00e9corations de No\u00ebl", "Decoraciones de Navidad", "Weihnachtsdekoration", "Decora\u00e7\u00f5es de Natal" },
            new[] { "Snow, lights and a candy cane, like the menu's holiday theme.", "Neige, guirlandes et sucre d'orge, comme le th\u00e8me de No\u00ebl du menu.", "Nieve, luces y un bast\u00f3n de caramelo, como el tema navide\u00f1o del men\u00fa.", "Schnee, Lichter und eine Zuckerstange, wie das Weihnachtsthema des Men\u00fcs.", "Neve, luzes e uma bengala doce, como o tema de Natal do menu." },
            new[] { "Language", "Langue", "Idioma", "Sprache", "Idioma" },
            new[] { "Open Kerosene folder", "Ouvrir le dossier Kerosene", "Abrir carpeta de Kerosene", "Kerosene-Ordner \u00f6ffnen", "Abrir pasta do Kerosene" },
            new[] { "Launcher settings file", "Fichier de r\u00e9glages", "Archivo de ajustes", "Einstellungsdatei", "Arquivo de config." },
            new[] { "A story-mode menu for GTA VI, built on ViceHook. This edition, by ArizakiDev, follows ACDevkit's Kerosene and merges every open pull request, with the launcher and the releases here.", "Un menu pour le mode histoire de GTA VI, construit sur ViceHook. Cette \u00e9dition, par ArizakiDev, suit le Kerosene d'ACDevkit et int\u00e8gre chaque pull request ouverte, avec le launcher et les versions ici.", "Un men\u00fa para el modo historia de GTA VI, sobre ViceHook. Esta edici\u00f3n, de ArizakiDev, sigue el Kerosene de ACDevkit e integra cada pull request abierta, con el launcher y las versiones aqu\u00ed.", "Ein Men\u00fc f\u00fcr den Story-Modus von GTA VI auf Basis von ViceHook. Diese Edition von ArizakiDev folgt ACDevkits Kerosene und \u00fcbernimmt jeden offenen Pull Request, mit Launcher und Versionen hier.", "Um menu para o modo hist\u00f3ria do GTA VI, feito sobre o ViceHook. Esta edi\u00e7\u00e3o, do ArizakiDev, segue o Kerosene do ACDevkit e inclui cada pull request aberto, com o launcher e as vers\u00f5es aqui." },
            new[] { "Original Kerosene", "Kerosene d'origine", "Kerosene original", "Original-Kerosene", "Kerosene original" },
            new[] { "Contributors", "Contributeurs", "Colaboradores", "Mitwirkende", "Colaboradores" },
            new[] { "From GitHub: ", "Depuis GitHub : ", "Desde GitHub: ", "Von GitHub: ", "Do GitHub: " },
            new[] { "commit", "commit", "commit", "Commit", "commit" },
            new[] { "commits", "commits", "commits", "Commits", "commits" },
            new[] { "Installing Kerosene ", "Installation de Kerosene ", "Instalando Kerosene ", "Kerosene wird installiert ", "Instalando o Kerosene " },
            new[] { "Downloading...", "T\u00e9l\u00e9chargement...", "Descargando...", "Wird heruntergeladen...", "Baixando..." },
            new[] { "Downloading... ", "T\u00e9l\u00e9chargement... ", "Descargando... ", "Wird heruntergeladen... ", "Baixando... " },
            new[] { "Installing...", "Installation...", "Instalando...", "Wird installiert...", "Instalando..." },
            new[] { "Installed.", "Install\u00e9.", "Instalado.", "Installiert.", "Instalado." },
            new[] { "It didn't finish: read the lines below.", "\u00c7a ne s'est pas termin\u00e9 : lis les lignes ci-dessous.", "No termin\u00f3: lee las l\u00edneas de abajo.", "Es wurde nicht fertig: lies die Zeilen unten.", "N\u00e3o terminou: leia as linhas abaixo." },
            new[] { "This release has no zip for this release type.", "Cette version n'a pas de zip pour ce type de version.", "Esta versi\u00f3n no tiene zip para este tipo.", "Diese Version hat kein Zip f\u00fcr diesen Typ.", "Esta vers\u00e3o n\u00e3o tem zip para este tipo." },
            new[] { "Close", "Fermer", "Cerrar", "Schlie\u00dfen", "Fechar" },
            new[] { "Open folder", "Ouvrir le dossier", "Abrir carpeta", "Ordner \u00f6ffnen", "Abrir pasta" },
        };

        static Dictionary<string, string[]> wordMap;

        static string T(string s)
        {
            if (lang == "en" || string.IsNullOrEmpty(s)) return s;
            if (wordMap == null)
            {
                wordMap = new Dictionary<string, string[]>();
                foreach (string[] w in Words) wordMap[w[0]] = w;
            }
            int li = Array.IndexOf(LangCodes, lang);
            if (li < 0) return s;
            string[] hit;
            if (wordMap.TryGetValue(s, out hit)) return hit[li];
            foreach (var kv in wordMap)
                if (kv.Key.EndsWith(" ") && s.StartsWith(kv.Key)) return kv.Value[li] + s.Substring(kv.Key.Length);
            return s;
        }

        // ---- Christmas: snow, a string of lights, a candy cane (the menu's holiday theme) ----

        void Step(float dt)
        {
            clock += dt;
            foreach (float[] f in flakes)
            {
                f[1] += f[3] * dt;
                f[0] += (float)Math.Sin(f[4] + clock * 0.8f) * 0.35f;
                if (f[1] > H + 4) { f[1] = -4; f[0] = rnd.Next(W); }
            }
        }

        void Xmas(Graphics g)
        {
            // candy cane under the header
            var bar = new Rectangle(184, 89, 682, 4);
            var old = g.Clip;
            using (var path = Round(bar, 2)) g.SetClip(path, CombineMode.Intersect);
            using (var b = new SolidBrush(Color.FromArgb(235, 240, 240, 245))) g.FillRectangle(b, bar);
            using (var b = new SolidBrush(Color.FromArgb(240, 0xE8, 0x2F, 0x3E)))
                for (int x = bar.X - 8; x < bar.Right; x += 18)
                    g.FillPolygon(b, new[] { new PointF(x, bar.Bottom), new PointF(x + 8, bar.Bottom), new PointF(x + 12, bar.Y), new PointF(x + 4, bar.Y) });
            g.Clip = old;

            // string of lights along the top edge
            Color[] cols = { Color.FromArgb(0xFF, 0x3B, 0x4E), Color.FromArgb(0x34, 0xD6, 0x7A), Color.FromArgb(0xFF, 0xD0, 0x4A), Color.FromArgb(0x5A, 0xC8, 0xFF) };
            var pts = new List<PointF>();
            for (int x = 20; x <= W - 20; x += 4) pts.Add(new PointF(x, 5 + 12 * (float)Math.Sin(Math.PI * (((x - 20) % 140) / 140.0))));
            using (var pen = new Pen(Color.FromArgb(150, 20, 70, 40), 2f)) g.DrawLines(pen, pts.ToArray());
            int n = 0;
            for (int x = 20; x <= W - 20; x += 28, ++n)
            {
                float y = 5 + 12 * (float)Math.Sin(Math.PI * (((x - 20) % 140) / 140.0)) + 5;
                float tw = 0.55f + 0.45f * (float)Math.Sin(clock * 3f + n * 1.7f);
                Color c = cols[n % cols.Length];
                using (var b = new SolidBrush(Color.FromArgb((int)(70 * tw), c))) g.FillEllipse(b, x - 9, y - 9, 18, 18);
                using (var b = new SolidBrush(Color.FromArgb((int)(120 + 135 * tw), c))) g.FillEllipse(b, x - 3.5f, y - 3.5f, 7, 7);
            }

            // snow
            foreach (float[] f in flakes)
                using (var b = new SolidBrush(Color.FromArgb(70 + (int)(f[2] * 30), 255, 255, 255)))
                    g.FillEllipse(b, f[0], f[1], f[2], f[2]);
        }

        // ---- Discord Rich Presence ----

        void Presence()
        {
            if (!optDiscord || discordId.Length == 0) return;
            string details = busy ? "Installing Kerosene" : "In the launcher";
            string state = installed != null ? "Installed: " + installed : "Not installed yet";
            rpc.Set(discordId, details, state);
        }

        void Browse()
        {
            using (var d = new FolderBrowserDialog())
            {
                d.Description = "The folder you start the game from (the one with larp.exe, vodka.exe, darner.exe...)";
                if (folder.Length > 0 && Directory.Exists(folder)) d.SelectedPath = folder;
                if (d.ShowDialog(this) != DialogResult.OK) return;
                folder = d.SelectedPath;
            }
            int found = Detect(folder);
            if (found >= 0) layerIndex = found;
            CheckFolder();
            SaveSettings();
            Invalidate();
        }

        static string[] ExesIn(string root)
        {
            var list = new List<string>();
            try
            {
                var stack = new Stack<KeyValuePair<string, int>>();
                stack.Push(new KeyValuePair<string, int>(root, 0));
                while (stack.Count > 0)
                {
                    var cur = stack.Pop();
                    foreach (string f in Directory.GetFiles(cur.Key, "*.exe")) list.Add(Path.GetFileName(f).ToLowerInvariant());
                    if (cur.Value < 2)
                        foreach (string d in Directory.GetDirectories(cur.Key)) stack.Push(new KeyValuePair<string, int>(d, cur.Value + 1));
                }
            }
            catch { }
            return list.ToArray();
        }

        static int Detect(string root)
        {
            string[] exes = ExesIn(root);
            for (int pass = 0; pass < 2; ++pass)
                for (int i = 0; i < Layers.Length; ++i)
                {
                    if ((pass == 0) == (i == 0)) continue;
                    foreach (string x in Layers[i].Exes) if (Array.IndexOf(exes, x) >= 0) return i;
                }
            return -1;
        }

        void CheckFolder()
        {
            noteKind = 0;
            if (folder.Length == 0) { folderOk = true; return; }
            if (!Directory.Exists(folder)) { folderOk = false; noteKind = 2; return; }
            string[] exes = ExesIn(folder);
            string zip = Layers[layerIndex].Zip;
            string name = zip == "larp" ? "larp" : "VIctory";
            foreach (Layer L in Layers)
                if (L.Zip == zip)
                    foreach (string x in L.Exes)
                        if (Array.IndexOf(exes, x) >= 0) { folderOk = true; noteKind = 1; noteA = x; noteB = name; return; }
            int other = Detect(folder);
            if (other >= 0) { folderOk = false; noteKind = 3; noteB = Layers[other].Zip == "larp" ? "larp" : "VIctory"; return; }
            if (Directory.Exists(Path.Combine(folder, "mods"))) { folderOk = true; noteKind = 4; return; }
            folderOk = false; noteKind = 5;
        }

        // ---- Releases ----

        void ReleasesPage(Graphics g)
        {
            var list = new Rectangle(184, 96, 684, 492);
            if (releases == null)
            {
                using (var f = F(10f)) Str(g, releaseError != null ? "Can't reach GitHub: " + releaseError : "Loading the releases...", f, releaseError != null ? Pal.Bad : Pal.Dim, 186, 110);
                if (releaseError != null) Pill(g, new Rectangle(184, 140, 140, 40), "Try again", null, false, true, () => FetchReleases());
                return;
            }
            const int rowH = 70;
            int maxScroll = Math.Max(0, releases.Count * rowH - list.Height + 8);
            relScroll = Math.Max(0, Math.Min(relScroll, maxScroll));
            g.SetClip(list);
            for (int i = 0; i < releases.Count; ++i)
            {
                int y = list.Y + i * rowH - relScroll;
                if (y + rowH < list.Y || y > list.Bottom) continue;
                Release r = releases[i];
                var row = new Rectangle(list.X, y, list.Width - 10, rowH - 10);
                Fill(g, row, 16, Pal.Card);
                bool isInstalled = installed != null && string.Equals(installed, r.Version, StringComparison.OrdinalIgnoreCase);
                using (var f = F(12f, FontStyle.Bold)) Str(g, r.Name.Length > 0 ? r.Name : r.Tag, f, Pal.Text, row.X + 18, row.Y + 10);
                using (var f = F(8.5f)) Str(g, r.Date + (i == 0 ? "   " + T("latest") : ""), f, i == 0 ? Pal.Violet : Pal.Dim, row.X + 18, row.Y + 36);
                if (isInstalled)
                {
                    var badge = new Rectangle(row.Right - 262, row.Y + 14, 86, 26);
                    Fill(g, badge, 13, Color.FromArgb(50, 0x3C, 0xF5, 0xBE));
                    using (var f = F(8.5f, FontStyle.Bold)) StrIn(g, "Installed", f, Pal.Good, badge, StringAlignment.Center, StringAlignment.Center);
                }
                Release rr = r;
                var btn = new Rectangle(row.Right - 160, row.Y + 9, 140, 34);
                bool inside = btn.Y >= list.Y && btn.Bottom <= list.Bottom;
                Pill(g, btn, isInstalled ? "Reinstall" : "Install", null, true, inside && !busy && folderOk, () => { selected = rr; StartInstall(rr); });
            }
            g.ResetClip();
            if (maxScroll > 0)
            {
                int th = Math.Max(40, list.Height * list.Height / (releases.Count * rowH));
                int ty = list.Y + (list.Height - th) * relScroll / maxScroll;
                Fill(g, new Rectangle(list.Right - 4, ty, 4, th), 2, Color.FromArgb(120, 0xA6, 0x6B, 0xFF));
            }
        }

        // ---- Settings ----

        void SettingsPage(Graphics g)
        {
            var area = new Rectangle(184, 96, 684, 492);
            const int step = 60;
            bool have = InstalledFolders().Count > 0;
            bool gameCheck = GameUpdateCheck();
            bool rpcOk = discordId.Length > 0;
            int total = 7 * step + 64 + 56;
            int maxScroll = Math.Max(0, total - area.Height + 8);
            setScroll = Math.Max(0, Math.Min(setScroll, maxScroll));
            g.SetClip(area);
            int y = area.Y - setScroll;
            Toggle(g, ref y, "Check for updates when the launcher starts", "Looks at GitHub once, at the start. Off: only Check again does.", optCheckStart, true, () => { optCheckStart = !optCheckStart; SaveSettings(); Invalidate(); });
            Toggle(g, ref y, "Install updates automatically", "Installs a newer release found at start, with your saved release and folder.", optAutoInstall, optCheckStart, () => { optAutoInstall = !optAutoInstall; SaveSettings(); Invalidate(); });
            Toggle(g, ref y, "Close the launcher after installing", "Handy when you start the game right after.", optCloseAfter, true, () => { optCloseAfter = !optCloseAfter; SaveSettings(); Invalidate(); });
            Toggle(g, ref y, "Greet me by my Windows name", "Home says Hi with the name of your Windows account. Off: just Welcome.", optName, true, () => { optName = !optName; SaveSettings(); Invalidate(); });
            Toggle(g, ref y, "Kerosene's own update check in game", have ? "The note in the game when a new release is out. Written to settings.ini of each install." : "Install Kerosene first: this changes its settings.ini.", gameCheck, have, () => SetGameUpdateCheck(!gameCheck));
            Toggle(g, ref y, "Discord Rich Presence", rpcOk ? "Shows on your Discord profile that you use Kerosene." : "Needs a Discord application ID: put discord_client_id=... in launcher.ini.", optDiscord && rpcOk, rpcOk, () => { optDiscord = !optDiscord; SaveSettings(); if (optDiscord) Presence(); else rpc.Close(); Invalidate(); });
            Toggle(g, ref y, "Christmas decorations", "Snow, lights and a candy cane, like the menu's holiday theme.", optXmas, true, () => { optXmas = !optXmas; SaveSettings(); Invalidate(); });
            // language
            var row = new Rectangle(184, y, 682, 56);
            Fill(g, row, 16, Pal.Card);
            using (var f = F(11f, FontStyle.Bold)) Str(g, "Language", f, Pal.Text, row.X + 20, row.Y + 16);
            int lx = row.X + 170;
            for (int i = 0; i < LangCodes.Length; ++i)
            {
                int idx = i;
                var chip = new Rectangle(lx, row.Y + 12, 96, 32);
                bool inside = chip.Y >= area.Y && chip.Bottom <= area.Bottom;
                Hot h = Reg(chip, () => { lang = LangCodes[idx]; SaveSettings(); Presence(); Invalidate(); }, inside);
                if (LangCodes[i] == lang) FillGrad(g, chip, 16, Pal.Violet, Pal.Pink, 0f);
                else Fill(g, chip, 16, h.Hover && inside ? Color.FromArgb(0x33, 0x28, 0x55) : Pal.Field);
                using (var f = F(9.5f, FontStyle.Bold)) StrIn(g, LangNames[i], f, Color.White, chip, StringAlignment.Center, StringAlignment.Center);
                lx += 100;
            }
            y += 64;
            bool bi = y >= area.Y && y + 40 <= area.Bottom;
            Pill(g, new Rectangle(184, y, 230, 40), "Open Kerosene folder", "\uE838", false, have && bi, OpenInstalled);
            Pill(g, new Rectangle(426, y, 220, 40), "Launcher settings file", null, false, bi, () => { SaveSettings(); Process.Start("explorer.exe", "/select,\"" + IniPath() + "\""); });
            g.ResetClip();
            if (maxScroll > 0)
            {
                int th = Math.Max(40, area.Height * area.Height / total);
                int ty = area.Y + (area.Height - th) * setScroll / maxScroll;
                Fill(g, new Rectangle(area.Right - 4, ty, 4, th), 2, Color.FromArgb(120, 0xA6, 0x6B, 0xFF));
            }
        }

        void Toggle(Graphics g, ref int y, string title, string desc, bool on, bool enabled, Action click)
        {
            var row = new Rectangle(184, y, 682, 54);
            bool inside = row.Y >= 96 && row.Bottom <= 590;
            Reg(row, click, enabled && inside);
            Fill(g, row, 16, Pal.Card);
            using (var f = F(11f, FontStyle.Bold)) Str(g, title, f, enabled ? Pal.Text : Pal.Dim, row.X + 20, row.Y + 8);
            using (var f = F(8.5f)) StrIn(g, desc, f, Pal.Dim, new Rectangle(row.X + 20, row.Y + 30, 560, 20), StringAlignment.Near, StringAlignment.Center);
            Switch(g, new Rectangle(row.Right - 84, row.Y + 13, 54, 28), on, enabled);
            y += 60;
        }

        static string GameSettingsPath(string folderPath) { return Path.Combine(Path.Combine(folderPath, "Kerosene"), "settings.ini"); }

        static bool GameUpdateCheck()
        {
            foreach (string f in InstalledFolders())
                try
                {
                    string p = GameSettingsPath(f);
                    if (!File.Exists(p)) continue;
                    var m = Regex.Match(File.ReadAllText(p), @"(?m)^\s*update_check\s*=\s*(\d+)");
                    return !m.Success || m.Groups[1].Value != "0";
                }
                catch { }
            return true;
        }

        void SetGameUpdateCheck(bool on)
        {
            foreach (string f in InstalledFolders())
                try
                {
                    string p = GameSettingsPath(f);
                    string text = File.Exists(p) ? File.ReadAllText(p) : "";
                    string line = "update_check=" + (on ? "1" : "0");
                    if (Regex.IsMatch(text, @"(?m)^\s*update_check\s*=")) text = Regex.Replace(text, @"(?m)^\s*update_check\s*=.*$", line);
                    else text = text.TrimEnd() + (text.Length > 0 ? "\r\n" : "") + line + "\r\n";
                    Directory.CreateDirectory(Path.GetDirectoryName(p));
                    File.WriteAllText(p, text);
                }
                catch { }
            Invalidate();
        }

        // ---- About ----

        void AboutPage(Graphics g)
        {
            Fill(g, new Rectangle(184, 96, 682, 96), 18, Pal.Card);
            using (var f = F(11f, FontStyle.Bold)) Str(g, "Kerosene Optimized", f, Pal.Text, 204, 106);
            using (var f = F(9f)) StrWrap(g, "A story-mode menu for GTA VI, built on ViceHook. This edition, by ArizakiDev, follows ACDevkit's Kerosene and merges every open pull request, with the launcher and the releases here.", f, Pal.Dim, new Rectangle(204, 132, 650, 56));
            Pill(g, new Rectangle(184, 204, 150, 34), "GitHub", "\uE774", false, true, () => Process.Start("https://github.com/" + Repo));
            Pill(g, new Rectangle(344, 204, 160, 34), "Original Kerosene", null, false, true, () => Process.Start("https://github.com/" + Upstream));
            Pill(g, new Rectangle(514, 204, 150, 34), "ViceHook", null, false, true, () => Process.Start("https://github.com/0x000NULL/vicehook"));

            using (var f = F(12f, FontStyle.Bold)) Str(g, "Contributors", f, Pal.Text, 184, 252);
            using (var f = F(8.5f)) Str(g, "From GitHub: " + Repo + "  /  " + Upstream, f, Pal.Dim, 186, 276);
            var area = new Rectangle(184, 300, 684, 288);
            if (people == null)
            {
                using (var f = F(10f)) Str(g, peopleError != null ? "Can't reach GitHub: " + peopleError : "Loading the contributors...", f, peopleError != null ? Pal.Bad : Pal.Dim, 186, 306);
                return;
            }
            const int cols = 4, cw = 168, ch = 74;
            int rows = (people.Count + cols - 1) / cols;
            int maxScroll = Math.Max(0, rows * ch - area.Height);
            aboutScroll = Math.Max(0, Math.Min(aboutScroll, maxScroll));
            g.SetClip(area);
            for (int i = 0; i < people.Count; ++i)
            {
                int cx = area.X + (i % cols) * (cw + 4), cy = area.Y + (i / cols) * ch - aboutScroll;
                if (cy + ch < area.Y || cy > area.Bottom) continue;
                Person p = people[i];
                var card = new Rectangle(cx, cy, cw, ch - 8);
                bool inside = card.Y >= area.Y && card.Bottom <= area.Bottom;
                Hot h = Reg(card, () => Process.Start(p.Url), inside);
                Fill(g, card, 14, h.Hover && inside ? Color.FromArgb(0x2B, 0x20, 0x4A) : Pal.Card);
                var av = new Rectangle(cx + 10, cy + 11, 40, 40);
                Image img = null;
                lock (avatars) avatars.TryGetValue(p.Login, out img);
                if (img != null)
                {
                    var old = g.Clip;
                    using (var path = new GraphicsPath()) { path.AddEllipse(av); g.SetClip(path, CombineMode.Intersect); }
                    g.DrawImage(img, av);
                    g.Clip = old;
                }
                else using (var b = new SolidBrush(Pal.Field)) g.FillEllipse(b, av);
                using (var f = F(9.5f, FontStyle.Bold)) StrIn(g, p.Login, f, Pal.Text, new Rectangle(cx + 58, cy + 10, cw - 64, 20), StringAlignment.Near, StringAlignment.Center);
                using (var f = F(8f)) StrIn(g, p.Count + " " + T(p.Count == 1 ? "commit" : "commits"), f, Pal.Dim, new Rectangle(cx + 58, cy + 32, cw - 64, 18), StringAlignment.Near, StringAlignment.Center);
            }
            g.ResetClip();
            if (maxScroll > 0)
            {
                int th = Math.Max(30, area.Height * area.Height / (rows * ch));
                int ty = area.Y + (area.Height - th) * aboutScroll / maxScroll;
                Fill(g, new Rectangle(area.Right - 4, ty, 4, th), 2, Color.FromArgb(120, 0xA6, 0x6B, 0xFF));
            }
        }

        // ---- install modal ----

        void Modal(Graphics g)
        {
            using (var b = new SolidBrush(Color.FromArgb(175, 8, 5, 16))) g.FillRectangle(b, 0, 0, W, H);
            Reg(new Rectangle(0, 0, W, H), () => { }, true);
            var card = new Rectangle(238, 110, 424, 370);
            Fill(g, card, 24, Pal.Panel);
            using (var pen = new Pen(Color.FromArgb(170, 0xA6, 0x6B, 0xFF), 1.5f)) using (var p = Round(card, 24)) g.DrawPath(pen, p);
            using (var f = F(14f, FontStyle.Bold)) StrIn(g, modalTitle, f, Pal.Text, new Rectangle(262, 128, 376, 30), StringAlignment.Near, StringAlignment.Center);
            using (var f = F(9f)) StrIn(g, modalLine, f, modalDone ? (modalOk ? Pal.Good : Pal.Bad) : Pal.Dim, new Rectangle(262, 160, 376, 22), StringAlignment.Near, StringAlignment.Center);
            Fill(g, new Rectangle(262, 192, 376, 10), 5, Pal.Field);
            if (progress >= 0) FillGrad(g, new Rectangle(262, 192, Math.Max(10, 376 * progress / 100), 10), 5, Pal.Violet, Pal.Pink, 0f);
            Fill(g, new Rectangle(262, 222, 376, 172), 12, Pal.Field);
            if (modalDone)
            {
                Pill(g, new Rectangle(500, 416, 138, 40), "Close", null, true, true, () => { modal = false; log.Visible = false; Invalidate(); });
                if (modalOk) Pill(g, new Rectangle(350, 416, 138, 40), "Open folder", null, false, true, OpenInstalled);
            }
        }

        // ---- input ----

        protected override void OnMouseMove(MouseEventArgs e)
        {
            if (dragging) { Location = new Point(Location.X + e.X - dragFrom.X, Location.Y + e.Y - dragFrom.Y); return; }
            bool hand = false;
            for (int i = hots.Count - 1; i >= 0; --i)
                if (hots[i].Rect.Contains(e.Location)) { hand = hots[i].Enabled && hots[i].Click != null; break; }
            Cursor = hand ? Cursors.Hand : Cursors.Default;
            Invalidate();
        }

        protected override void OnMouseLeave(EventArgs e) { Invalidate(); }

        protected override void OnMouseDown(MouseEventArgs e)
        {
            if (e.Button != MouseButtons.Left) return;
            for (int i = hots.Count - 1; i >= 0; --i)
                if (hots[i].Rect.Contains(e.Location))
                {
                    if (hots[i].Enabled && hots[i].Click != null) hots[i].Click();
                    return;
                }
            if (e.Y < 90 && e.X > 170) { dragging = true; dragFrom = e.Location; Capture = true; }
        }

        protected override void OnMouseUp(MouseEventArgs e) { dragging = false; Capture = false; }

        protected override void OnMouseWheel(MouseEventArgs e)
        {
            if (modal) return;
            if (page == PageId.Settings) setScroll -= e.Delta / 2;
            else if (page == PageId.Releases) relScroll -= e.Delta / 2;
            else if (page == PageId.About) aboutScroll -= e.Delta / 2;
            Invalidate();
        }

        void UI(Action a) { if (IsHandleCreated) BeginInvoke(a); }

        void Log(string text)
        {
            if (InvokeRequired) { BeginInvoke((Action)(() => Log(text))); return; }
            log.AppendText(text + "\r\n");
        }

        void SetStatus(string s, Color c) { UI(() => { status = s; statusColour = c; Invalidate(); }); }

        // ---- what is installed ----

        static List<string> InstalledFolders()
        {
            var list = new List<string>();
            try
            {
                string f = Path.Combine(DataDir(), "installs.txt");
                if (!File.Exists(f)) return list;
                foreach (string line in File.ReadAllLines(f))
                    foreach (string part in line.Split('|'))
                    {
                        string p = part.Trim().Trim('"');
                        if (p.Length > 3 && Directory.Exists(p) && !list.Contains(p)) list.Add(p);
                    }
            }
            catch { }
            return list;
        }

        static string VersionIn(string folderPath)
        {
            foreach (string rel in new[] { @"Kerosene\version.txt", "version.txt" })
            {
                try
                {
                    string p = Path.Combine(folderPath, rel);
                    if (File.Exists(p)) return File.ReadAllText(p).Trim();
                }
                catch { }
            }
            return null;
        }

        void ShowInstalled()
        {
            string best = null;
            foreach (string f in InstalledFolders()) { string v = VersionIn(f); if (v != null) { best = v; break; } }
            installed = best;
            Invalidate();
        }

        void OpenInstalled()
        {
            foreach (string f in InstalledFolders())
            {
                string k = Path.Combine(f, "Kerosene");
                Process.Start("explorer.exe", "\"" + (Directory.Exists(k) ? k : f) + "\"");
                return;
            }
        }

        // ---- GitHub ----

        static string Get(string url)
        {
            ServicePointManager.SecurityProtocol = (SecurityProtocolType)3072 | (SecurityProtocolType)768 | SecurityProtocolType.Tls;
            var req = (HttpWebRequest)WebRequest.Create(url);
            req.UserAgent = "KeroseneLauncher";
            req.Timeout = 20000;
            using (var resp = req.GetResponse())
            using (var r = new StreamReader(resp.GetResponseStream(), Encoding.UTF8))
                return r.ReadToEnd();
        }

        static object Json(string text)
        {
            var js = new JavaScriptSerializer { MaxJsonLength = int.MaxValue };
            return js.DeserializeObject(text);
        }

        static string S(object o) { return o == null ? "" : o.ToString(); }

        void StartUp()
        {
            if (optCheckStart) FetchReleases();
            else SetStatus("Not checked yet. Press Check again.", Pal.Dim);
        }

        void FetchReleases()
        {
            if (busy) return;
            SetStatus("Checking GitHub...", Pal.Dim);
            ThreadPool.QueueUserWorkItem(_ =>
            {
                try
                {
                    var arr = (object[])Json(Get("https://api.github.com/repos/" + Repo + "/releases?per_page=40"));
                    var list = new List<Release>();
                    foreach (object o in arr)
                    {
                        var d = (Dictionary<string, object>)o;
                        if (d.ContainsKey("draft") && (bool)d["draft"]) continue;
                        var r = new Release { Tag = S(d["tag_name"]), Name = S(d["name"]), Date = S(d["published_at"]) };
                        if (r.Date.Length >= 10) r.Date = r.Date.Substring(0, 10);
                        foreach (object a in (object[])d["assets"])
                        {
                            var ad = (Dictionary<string, object>)a;
                            r.Assets[S(ad["name"])] = S(ad["browser_download_url"]);
                        }
                        list.Add(r);
                    }
                    if (list.Count == 0) throw new Exception("no release found");
                    UI(() =>
                    {
                        releases = list;
                        releaseError = null;
                        ShowInstalled();
                        bool same = installed != null && string.Equals(installed, list[0].Version, StringComparison.OrdinalIgnoreCase);
                        status = same ? "You are up to date." : installed != null ? "A newer release is out: " + list[0].Version.Replace("-alpha", "") + "." : "Ready to install.";
                        statusColour = same ? Pal.Good : Pal.Text;
                        Invalidate();
                        if (optAutoInstall && optCheckStart && !same && installed != null && folderOk && !busy && !autoDone)
                        {
                            autoDone = true;
                            StartInstall(list[0]);
                        }
                    });
                }
                catch (Exception ex)
                {
                    string m = ex.Message;
                    UI(() => { releaseError = m; status = "Can't reach GitHub: " + m; statusColour = Pal.Bad; Invalidate(); });
                }
            });
        }

        void LoadPeople()
        {
            if (people != null || peopleLoading) return;
            peopleLoading = true;
            ThreadPool.QueueUserWorkItem(_ =>
            {
                try
                {
                    var all = new List<Person>();
                    foreach (string repo in new[] { Repo, Upstream })
                    {
                        foreach (object o in (object[])Json(Get("https://api.github.com/repos/" + repo + "/contributors?per_page=100")))
                        {
                            var d = (Dictionary<string, object>)o;
                            string login = S(d["login"]);
                            if (login.EndsWith("[bot]")) continue;
                            int n = Convert.ToInt32(d["contributions"]);
                            Person have = all.Find(x => x.Login == login);
                            if (have != null) { have.Count += n; continue; }
                            string av = S(d["avatar_url"]);
                            all.Add(new Person { Login = login, Url = S(d["html_url"]), Avatar = av + (av.Contains("?") ? "&" : "?") + "s=80", Count = n });
                        }
                    }
                    all.Sort((a, b) =>
                    {
                        int ra = a.Login == "ArizakiDev" ? 0 : a.Login == "ACDevkit" ? 1 : 2, rb = b.Login == "ArizakiDev" ? 0 : b.Login == "ACDevkit" ? 1 : 2;
                        return ra != rb ? ra.CompareTo(rb) : b.Count.CompareTo(a.Count);
                    });
                    UI(() => { people = all; Invalidate(); });
                    foreach (Person p in all)
                        try
                        {
                            var req = (HttpWebRequest)WebRequest.Create(p.Avatar);
                            req.UserAgent = "KeroseneLauncher";
                            using (var resp = req.GetResponse())
                            using (var s = resp.GetResponseStream())
                            {
                                var ms = new MemoryStream();
                                s.CopyTo(ms);
                                ms.Position = 0;
                                var img = Image.FromStream(ms);
                                lock (avatars) avatars[p.Login] = img;
                            }
                            UI(() => Invalidate());
                        }
                        catch { }
                }
                catch (Exception ex) { string m = ex.Message; peopleLoading = false; UI(() => { peopleError = m; Invalidate(); }); }
            });
        }

        // ---- install ----

        void StartInstall(Release rel)
        {
            if (busy || rel == null) return;
            Layer layer = Layers[layerIndex];
            string zipName = null, sumsName = null;
            foreach (var kv in rel.Assets)
            {
                if (kv.Key.EndsWith("-" + layer.Zip + ".zip", StringComparison.OrdinalIgnoreCase)) zipName = kv.Key;
                if (kv.Key.EndsWith("SHA256SUMS.txt", StringComparison.OrdinalIgnoreCase)) sumsName = kv.Key;
            }
            modal = true; modalDone = false; modalOk = false; progress = 0;
            modalTitle = "Installing Kerosene " + rel.Version.Replace("-alpha", "");
            Presence();
            log.Text = "";
            log.Visible = true;
            if (zipName == null)
            {
                modalLine = "This release has no zip for this release type.";
                modalDone = true; progress = -1;
                Log("Pick another release on the Releases page.");
                Invalidate();
                return;
            }
            busy = true;
            modalLine = "Downloading...";
            Invalidate();
            string zipUrl = rel.Assets[zipName];
            string sumsUrl = sumsName != null ? rel.Assets[sumsName] : null;
            string arg = folder.Length > 0 ? "\"" + folder + "\"" : layer.Arg;
            ThreadPool.QueueUserWorkItem(_ =>
            {
                string work = Path.Combine(Path.GetTempPath(), "KeroseneLauncher-" + Guid.NewGuid().ToString("N").Substring(0, 8));
                bool ok = false;
                try
                {
                    Directory.CreateDirectory(work);
                    string zip = Path.Combine(work, zipName);
                    Log("Downloading " + zipName + "...");
                    Download(zipUrl, zip);
                    if (sumsUrl != null)
                    {
                        string want = null;
                        foreach (string line in Get(sumsUrl).Split('\n'))
                        {
                            string[] p = line.Trim().Split(new[] { ' ', '*' }, StringSplitOptions.RemoveEmptyEntries);
                            if (p.Length >= 2 && string.Equals(p[1], zipName, StringComparison.OrdinalIgnoreCase)) want = p[0];
                        }
                        string have = Sha256(zip);
                        if (want == null || !string.Equals(want, have, StringComparison.OrdinalIgnoreCase))
                            throw new Exception("the download doesn't match the SHA-256 list: nothing was installed");
                        Log("SHA-256 checked.");
                    }
                    UI(() => { modalLine = "Installing..."; progress = 100; Invalidate(); });
                    string dir = Path.Combine(work, "x");
                    Log("Unpacking...");
                    ZipFile.ExtractToDirectory(zip, dir);
                    string bat = Path.Combine(dir, "install.bat");
                    if (!File.Exists(bat)) throw new Exception("install.bat is not in the zip");
                    Log("Running install.bat...");
                    var psi = new ProcessStartInfo("cmd.exe", "/c \"\"" + bat + "\" /y /nopause" + (arg.Length > 0 ? " " + arg : "") + " < NUL\"")
                    {
                        WorkingDirectory = dir,
                        UseShellExecute = false,
                        CreateNoWindow = true,
                        RedirectStandardOutput = true,
                        RedirectStandardError = true
                    };
                    using (var p = Process.Start(psi))
                    {
                        p.OutputDataReceived += (s, e) => { if (e.Data != null) Log(e.Data); };
                        p.ErrorDataReceived += (s, e) => { if (e.Data != null) Log(e.Data); };
                        p.BeginOutputReadLine();
                        p.BeginErrorReadLine();
                        p.WaitForExit();
                        ok = p.ExitCode == 0;
                        Log(ok ? "Done." : "The installer stopped (code " + p.ExitCode + "). INSTALL.txt in the zip has the manual steps.");
                    }
                }
                catch (Exception ex)
                {
                    Log("Failed: " + ex.Message);
                }
                finally
                {
                    try { Directory.Delete(work, true); } catch { }
                    busy = false;
                    UI(() =>
                    {
                        modalDone = true; modalOk = ok;
                        modalLine = ok ? "Installed." : "It didn't finish: read the lines below.";
                        Presence();
                        progress = ok ? 100 : -1;
                        selected = null;
                        ShowInstalled();
                        if (ok && optCloseAfter) Close();
                    });
                }
            });
        }

        void Download(string url, string path)
        {
            ServicePointManager.SecurityProtocol = (SecurityProtocolType)3072 | (SecurityProtocolType)768 | SecurityProtocolType.Tls;
            var req = (HttpWebRequest)WebRequest.Create(url);
            req.UserAgent = "KeroseneLauncher";
            using (var resp = (HttpWebResponse)req.GetResponse())
            using (var input = resp.GetResponseStream())
            using (var output = File.Create(path))
            {
                long total = resp.ContentLength, done = 0;
                var buf = new byte[81920];
                int n, last = -1;
                while ((n = input.Read(buf, 0, buf.Length)) > 0)
                {
                    output.Write(buf, 0, n);
                    done += n;
                    if (total > 0)
                    {
                        int pct = (int)(done * 100 / total);
                        if (pct != last) { last = pct; UI(() => { progress = pct; modalLine = "Downloading... " + pct + "%"; Invalidate(); }); }
                    }
                }
            }
        }

        static string Sha256(string path)
        {
            using (var sha = SHA256.Create())
            using (var f = File.OpenRead(path))
            {
                var h = sha.ComputeHash(f);
                var sb = new StringBuilder();
                foreach (byte b in h) sb.Append(b.ToString("x2"));
                return sb.ToString();
            }
        }
    }
}
