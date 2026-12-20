// Kerosene Launcher - installs and updates Kerosene Optimized (by ArizakiDev).
// One small Windows program, built with the C# compiler that ships with Windows (build_launcher.bat): no .NET to install.
// It asks GitHub for the newest release, downloads the zip for your game layer, checks it against the release's SHA-256 list,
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
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;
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

    // The menu's palette (src/ui.cpp: Vice Violet accent, the banner's two purples).
    internal static class Pal
    {
        public static readonly Color BgTop = Color.FromArgb(0x2A, 0x14, 0x50);
        public static readonly Color BgBottom = Color.FromArgb(0x0F, 0x0A, 0x1C);
        public static readonly Color Panel = Color.FromArgb(0x16, 0x10, 0x26);
        public static readonly Color Card = Color.FromArgb(0x21, 0x19, 0x38);
        public static readonly Color Field = Color.FromArgb(0x1C, 0x15, 0x30);
        public static readonly Color Violet = Color.FromArgb(0xA6, 0x6B, 0xFF);
        public static readonly Color Pink = Color.FromArgb(0xFF, 0x5F, 0xA8);
        public static readonly Color Text = Color.FromArgb(0xF2, 0xEE, 0xFF);
        public static readonly Color Dim = Color.FromArgb(0x9C, 0x92, 0xB8);
        public static readonly Color Good = Color.FromArgb(0x3C, 0xF5, 0xBE);
    }

    internal sealed class Hot
    {
        public Rectangle Rect;
        public Action Click;
        public bool Hover;
        public Func<bool> Enabled;
    }

    internal sealed class MainForm : Form
    {
        const string Repo = "ArizakiDev/Kerosene-Optimized";
        const string Page = "https://github.com/" + Repo + "/releases/latest";

        readonly TextBox folderBox = new TextBox();
        readonly TextBox log = new TextBox();
        readonly List<Hot> hots = new List<Hot>();

        Hot browseHot, installHot, checkHot, larpHot, victoryHot, closeHot, minHot, homeHot, openHot, pageHot, aboutHot;
        bool larp = true;
        string installed = null;
        string latest = null;
        string status = "Checking GitHub...";
        Color statusColour = Pal.Dim;
        int progress = -1;
        string latestTag = "";
        Dictionary<string, string> assets = new Dictionary<string, string>();
        volatile bool busy;
        Point dragFrom;
        bool dragging;

        [System.Runtime.InteropServices.DllImport("user32.dll", CharSet = System.Runtime.InteropServices.CharSet.Unicode)]
        static extern IntPtr SendMessage(IntPtr h, int msg, IntPtr wp, string lp);

        public MainForm()
        {
            Text = "Kerosene Launcher";
            ClientSize = new Size(860, 620);
            FormBorderStyle = FormBorderStyle.None;
            StartPosition = FormStartPosition.CenterScreen;
            DoubleBuffered = true;
            SetStyle(ControlStyles.AllPaintingInWmPaint | ControlStyles.UserPaint | ControlStyles.OptimizedDoubleBuffer, true);
            Font = new Font("Segoe UI", 9f);

            folderBox.BorderStyle = BorderStyle.None;
            folderBox.BackColor = Pal.Field;
            folderBox.ForeColor = Pal.Text;
            folderBox.Font = new Font("Segoe UI", 10f);
            folderBox.SetBounds(222, 413, 468, 20);
            log.BorderStyle = BorderStyle.None;
            log.BackColor = Pal.Field;
            log.ForeColor = Pal.Dim;
            log.Font = new Font("Consolas", 8.5f);
            log.Multiline = true;
            log.ReadOnly = true;
            log.ScrollBars = ScrollBars.None;
            log.SetBounds(222, 508, 584, 62);
            Load += (s, e) => SendMessage(folderBox.Handle, 0x1501, (IntPtr)0, "empty: the installer finds the game by itself");
            Controls.Add(folderBox);
            Controls.Add(log);

            closeHot = Add(new Rectangle(812, 34, 26, 26), () => Close());
            minHot = Add(new Rectangle(782, 34, 26, 26), () => WindowState = FormWindowState.Minimized);
            homeHot = Add(new Rectangle(24, 96, 150, 54), () => CheckAsync());
            installHot = Add(new Rectangle(200, 452, 210, 46), () => StartInstall(), () => !busy && latestTag.Length > 0);
            checkHot = Add(new Rectangle(420, 452, 130, 46), () => CheckAsync(), () => !busy);
            browseHot = Add(new Rectangle(704, 408, 102, 30), () => Browse());
            larpHot = Add(new Rectangle(200, 308, 300, 66), () => { larp = true; Invalidate(); });
            victoryHot = Add(new Rectangle(510, 308, 296, 66), () => { larp = false; Invalidate(); });
            openHot = Add(new Rectangle(24, 168, 150, 54), () => OpenInstalled());
            pageHot = Add(new Rectangle(24, 240, 150, 54), () => Process.Start(Page));
            aboutHot = Add(new Rectangle(24, 312, 150, 54), () => Process.Start("https://github.com/ArizakiDev/Kerosene-Optimized"));

            Load += (s, e) => { ShowInstalled(); CheckAsync(); };
        }

        Hot Add(Rectangle r, Action click, Func<bool> enabled = null)
        {
            var h = new Hot { Rect = r, Click = click, Enabled = enabled };
            hots.Add(h);
            return h;
        }

        // ---- painting ----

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
            using (var b = new SolidBrush(c)) g.DrawString(s, f, b, x, y);
        }

        static void StrIn(Graphics g, string s, Font f, Color c, Rectangle r, StringAlignment h, StringAlignment v)
        {
            using (var b = new SolidBrush(c))
            using (var sf = new StringFormat { Alignment = h, LineAlignment = v, Trimming = StringTrimming.EllipsisCharacter })
                g.DrawString(s, f, b, r, sf);
        }

        bool On(Hot h) { return h.Enabled == null || h.Enabled(); }

        void SideItem(Graphics g, Hot h, string glyph, string label, bool selected)
        {
            var r = h.Rect;
            if (selected || h.Hover)
            {
                var pill = new Rectangle(r.X + 14, r.Y + 6, r.Width - 28, r.Height - 12);
                Fill(g, pill, 18, Color.FromArgb(selected ? 70 : 40, 255, 255, 255));
            }
            using (var icons = new Font("Segoe MDL2 Assets", 15f))
                StrIn(g, glyph, icons, Color.White, new Rectangle(r.X + 24, r.Y, 34, r.Height), StringAlignment.Center, StringAlignment.Center);
            using (var f = new Font("Segoe UI Semibold", 10f))
                StrIn(g, label, f, Color.White, new Rectangle(r.X + 62, r.Y, r.Width - 66, r.Height), StringAlignment.Near, StringAlignment.Center);
        }

        void Pill(Graphics g, Hot h, string text, bool primary, string glyph)
        {
            bool en = On(h);
            var r = h.Rect;
            if (primary)
            {
                Color a = en ? Pal.Violet : Color.FromArgb(70, 60, 100), b = en ? Pal.Pink : Color.FromArgb(70, 60, 100);
                if (h.Hover && en) { a = ControlPaint.Light(a, 0.2f); b = ControlPaint.Light(b, 0.2f); }
                FillGrad(g, r, r.Height / 2, a, b, 0f);
            }
            else Fill(g, r, r.Height / 2, h.Hover && en ? Color.FromArgb(0x33, 0x28, 0x55) : Pal.Card);
            Color tc = en ? Color.White : Pal.Dim;
            using (var f = new Font("Segoe UI Semibold", 10.5f))
            {
                if (glyph == null) StrIn(g, text, f, tc, r, StringAlignment.Center, StringAlignment.Center);
                else
                {
                    StrIn(g, text, f, tc, new Rectangle(r.X + 20, r.Y, r.Width - 20, r.Height), StringAlignment.Center, StringAlignment.Center);
                    using (var icons = new Font("Segoe MDL2 Assets", 12f))
                        StrIn(g, glyph, icons, tc, new Rectangle(r.X + 22, r.Y, 30, r.Height), StringAlignment.Center, StringAlignment.Center);
                }
            }
        }

        protected override void OnPaint(PaintEventArgs e)
        {
            var g = e.Graphics;
            g.SmoothingMode = SmoothingMode.AntiAlias;
            g.TextRenderingHint = TextRenderingHint.ClearTypeGridFit;

            using (var bg = new LinearGradientBrush(ClientRectangle, Pal.BgTop, Pal.BgBottom, 60f)) g.FillRectangle(bg, ClientRectangle);
            var panel = new Rectangle(24, 24, 812, 572);
            Fill(g, panel, 30, Pal.Panel);

            // sidebar: the accent gradient, rounded like the reference
            var side = new Rectangle(24, 24, 150, 572);
            FillGrad(g, side, 30, Pal.Violet, Pal.Pink, 70f);
            using (var f = new Font("Segoe UI", 15f, FontStyle.Bold))
                StrIn(g, "KEROSENE", f, Color.White, new Rectangle(24, 40, 150, 34), StringAlignment.Center, StringAlignment.Center);
            using (var f = new Font("Segoe UI", 8f))
                StrIn(g, "Optimized", f, Color.FromArgb(220, 255, 255, 255), new Rectangle(24, 68, 150, 18), StringAlignment.Center, StringAlignment.Center);
            SideItem(g, homeHot, "\uE80F", "Home", true);
            SideItem(g, openHot, "\uE8B7", "My install", false);
            SideItem(g, pageHot, "\uE896", "Releases", false);
            SideItem(g, aboutHot, "\uE946", "About", false);
            using (var f = new Font("Segoe UI", 8f))
                StrIn(g, "by ArizakiDev", f, Color.FromArgb(230, 255, 255, 255), new Rectangle(24, 556, 150, 24), StringAlignment.Center, StringAlignment.Center);

            // header
            using (var f = new Font("Segoe UI", 20f, FontStyle.Bold)) Str(g, "Hi, " + Environment.UserName, f, Pal.Text, 198, 34);
            using (var f = new Font("Segoe UI", 9.5f)) Str(g, "Install and update Kerosene from one place.", f, Pal.Dim, 201, 72);
            using (var f = new Font("Segoe MDL2 Assets", 10f))
            {
                StrIn(g, "\uE921", f, closeHot.Hover ? Color.White : Pal.Dim, minHot.Rect, StringAlignment.Center, StringAlignment.Center);
                StrIn(g, "\uE8BB", f, closeHot.Hover ? Pal.Pink : Pal.Dim, closeHot.Rect, StringAlignment.Center, StringAlignment.Center);
            }

            // cards
            var cA = new Rectangle(200, 104, 200, 118);
            FillGrad(g, cA, 16, Pal.Violet, Pal.Pink, 60f);
            using (var f = new Font("Segoe UI Semibold", 10f)) Str(g, "Installed", f, Color.White, 216, 116);
            using (var f = new Font("Segoe UI", 19f, FontStyle.Bold))
                StrIn(g, installed != null ? installed.Replace("-alpha", "") : "none", f, Color.White, new Rectangle(214, 148, 180, 40), StringAlignment.Near, StringAlignment.Center);
            using (var f = new Font("Segoe UI", 8.5f)) Str(g, installed != null ? "on this PC" : "nothing found yet", f, Color.FromArgb(230, 255, 255, 255), 216, 192);

            var cB = new Rectangle(416, 104, 200, 118);
            Fill(g, cB, 16, Pal.Card);
            using (var f = new Font("Segoe UI Semibold", 10f)) Str(g, "Latest release", f, Pal.Text, 432, 116);
            using (var f = new Font("Segoe UI", 19f, FontStyle.Bold))
                StrIn(g, latest != null ? latest.Replace("-alpha", "") : "...", f, Pal.Violet, new Rectangle(430, 148, 180, 40), StringAlignment.Near, StringAlignment.Center);
            using (var f = new Font("Segoe UI", 8.5f)) Str(g, "alpha, on GitHub", f, Pal.Dim, 432, 192);

            var cC = new Rectangle(632, 104, 174, 118);
            Fill(g, cC, 16, Pal.Card);
            using (var f = new Font("Segoe UI Semibold", 10f)) Str(g, "Status", f, Pal.Text, 648, 116);
            StrIn(g, status, Font, statusColour, new Rectangle(646, 142, 150, 44), StringAlignment.Near, StringAlignment.Near);
            if (progress >= 0)
            {
                var track = new Rectangle(648, 196, 142, 8);
                Fill(g, track, 4, Pal.Field);
                if (progress > 0) FillGrad(g, new Rectangle(648, 196, Math.Max(8, 142 * progress / 100), 8), 4, Pal.Violet, Pal.Pink, 0f);
            }

            // game layer tiles
            using (var f = new Font("Segoe UI Semibold", 12f, FontStyle.Bold)) Str(g, "Game layer", f, Pal.Text, 200, 252);
            using (var f = new Font("Segoe UI", 8.5f)) Str(g, "Pick the one you start the game with", f, Pal.Dim, 200, 280);
            Tile(g, larpHot.Rect, larp, "larp", "Vodka, Nerr, MiniXS, bandaid, SHADDER...");
            Tile(g, victoryHot.Rect, !larp, "VIctory / darner", "foxhound, Ocean Drive");

            // folder
            using (var f = new Font("Segoe UI Semibold", 12f, FontStyle.Bold)) Str(g, "Game folder", f, Pal.Text, 200, 380);
            Fill(g, new Rectangle(200, 408, 494, 30), 15, Pal.Field);
            Pill(g, browseHot, "Browse", false, null);

            Pill(g, installHot, "Install / Update", true, "\uE896");
            Pill(g, checkHot, "Check again", false, null);

            // log
            Fill(g, new Rectangle(200, 506, 606, 66), 12, Pal.Field);
        }

        void Tile(Graphics g, Rectangle r, bool selected, string title, string sub)
        {
            if (selected) FillGrad(g, r, 16, Pal.Violet, Pal.Pink, 30f);
            else Fill(g, r, 16, Pal.Card);
            using (var f = new Font("Segoe UI Semibold", 12f)) Str(g, title, f, selected ? Color.White : Pal.Text, r.X + 18, r.Y + 16);
            using (var f = new Font("Segoe UI", 8.5f)) Str(g, sub, f, selected ? Color.FromArgb(230, 255, 255, 255) : Pal.Dim, r.X + 18, r.Y + 44);
            using (var f = new Font("Segoe MDL2 Assets", 12f))
                StrIn(g, selected ? "\uE73E" : "\uE739", f, selected ? Color.White : Pal.Dim, new Rectangle(r.Right - 44, r.Y + 8, 32, 32), StringAlignment.Center, StringAlignment.Center);
        }

        // ---- mouse ----

        protected override void OnMouseMove(MouseEventArgs e)
        {
            if (dragging) { Location = new Point(Location.X + e.X - dragFrom.X, Location.Y + e.Y - dragFrom.Y); return; }
            bool any = false, changed = false;
            foreach (var h in hots)
            {
                bool over = h.Rect.Contains(e.Location);
                if (over != h.Hover) { h.Hover = over; changed = true; }
                if (over && On(h)) any = true;
            }
            Cursor = any ? Cursors.Hand : Cursors.Default;
            if (changed) Invalidate();
        }

        protected override void OnMouseLeave(EventArgs e)
        {
            foreach (var h in hots) h.Hover = false;
            Invalidate();
        }

        protected override void OnMouseDown(MouseEventArgs e)
        {
            if (e.Button != MouseButtons.Left) return;
            foreach (var h in hots)
                if (h.Rect.Contains(e.Location)) { if (On(h)) h.Click(); return; }
            if (e.Y < 100) { dragging = true; dragFrom = e.Location; Capture = true; }
        }

        protected override void OnMouseUp(MouseEventArgs e) { dragging = false; Capture = false; }

        void Browse()
        {
            using (var d = new FolderBrowserDialog())
            {
                d.Description = "The folder you start the game from (the one with larp.exe, vodka.exe, darner.exe...)";
                if (d.ShowDialog(this) == DialogResult.OK) { folderBox.Text = d.SelectedPath; Invalidate(); }
            }
        }

        void Log(string text)
        {
            if (InvokeRequired) { BeginInvoke((Action)(() => Log(text))); return; }
            log.AppendText(text + "\r\n");
        }

        void UI(Action a) { if (InvokeRequired) BeginInvoke(a); else a(); }

        void SetStatus(string s, Color c, int pct)
        {
            UI(() => { status = s; statusColour = c; progress = pct; Invalidate(); });
        }

        // ---- what is installed (install.bat notes each folder in installs.txt and writes Kerosene\version.txt) ----

        static string DataDir() { return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), "Kerosene"); }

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

        static string VersionIn(string folder)
        {
            foreach (string rel in new[] { @"Kerosene\version.txt", "version.txt" })
            {
                try
                {
                    string p = Path.Combine(folder, rel);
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
            MessageBox.Show(this, "No Kerosene install is noted yet. Press Install / Update first.", "Kerosene Launcher");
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

        void CheckAsync()
        {
            if (busy) return;
            SetStatus("Checking GitHub...", Pal.Dim, -1);
            ThreadPool.QueueUserWorkItem(_ =>
            {
                try
                {
                    string json = Get("https://api.github.com/repos/" + Repo + "/releases/latest");
                    var tag = Regex.Match(json, "\"tag_name\"\\s*:\\s*\"([^\"]+)\"");
                    if (!tag.Success) throw new Exception("no release found");
                    var found = new Dictionary<string, string>();
                    foreach (Match m in Regex.Matches(json, "\"browser_download_url\"\\s*:\\s*\"([^\"]+)\""))
                        found[Path.GetFileName(m.Groups[1].Value)] = m.Groups[1].Value;
                    latestTag = tag.Groups[1].Value;
                    assets = found;
                    UI(() =>
                    {
                        latest = latestTag.TrimStart('v');
                        ShowInstalled();
                        bool same = installed != null && string.Equals(installed, latest, StringComparison.OrdinalIgnoreCase);
                        status = same ? "You are up to date." : installed != null ? "An update is ready." : "Ready to install.";
                        statusColour = same ? Pal.Good : Pal.Text;
                        progress = -1;
                        Invalidate();
                    });
                }
                catch (Exception ex)
                {
                    SetStatus("Can't reach GitHub: " + ex.Message, Color.Salmon, -1);
                }
            });
        }

        // ---- install ----

        void StartInstall()
        {
            if (busy || latestTag.Length == 0) return;
            string layer = larp ? "larp" : "victory-darner";
            string zipName = null, sumsName = null;
            foreach (var kv in assets)
            {
                if (kv.Key.EndsWith("-" + layer + ".zip", StringComparison.OrdinalIgnoreCase)) zipName = kv.Key;
                if (kv.Key.EndsWith("SHA256SUMS.txt", StringComparison.OrdinalIgnoreCase)) sumsName = kv.Key;
            }
            if (zipName == null) { MessageBox.Show(this, "This release has no " + layer + " zip.", "Kerosene Launcher"); return; }
            string folder = folderBox.Text.Trim().Trim('"');
            if (folder.Length > 0 && !Directory.Exists(folder)) { MessageBox.Show(this, "That folder doesn't exist.", "Kerosene Launcher"); return; }
            busy = true;
            SetStatus("Downloading...", Pal.Text, 0);
            string zipUrl = assets[zipName];
            string sumsUrl = sumsName != null ? assets[sumsName] : null;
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
                    SetStatus("Installing...", Pal.Text, 100);
                    string dir = Path.Combine(work, "x");
                    Log("Unpacking...");
                    ZipFile.ExtractToDirectory(zip, dir);
                    string bat = Path.Combine(dir, "install.bat");
                    if (!File.Exists(bat)) throw new Exception("install.bat is not in the zip");
                    Log("Running install.bat...");
                    var psi = new ProcessStartInfo("cmd.exe", "/c \"\"" + bat + "\" /y /nopause" + (folder.Length > 0 ? " \"" + folder + "\"" : "") + " < NUL\"")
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
                        Log(ok ? "Done." : "The installer stopped (code " + p.ExitCode + "). Read the lines above; INSTALL.txt in the zip has the manual steps.");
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
                    UI(() => { ShowInstalled(); });
                    SetStatus(ok ? "Installed." : "It didn't finish: see the log.", ok ? Pal.Good : Color.Salmon, -1);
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
                        if (pct != last) { last = pct; SetStatus("Downloading... " + pct + "%", Pal.Text, pct); }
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
