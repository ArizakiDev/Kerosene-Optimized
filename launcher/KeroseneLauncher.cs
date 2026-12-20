// Kerosene Launcher - installs and updates Kerosene Optimized (by ArizakiDev).
// One small Windows program, built with the C# compiler that ships with Windows (build_launcher.bat): no .NET to install.
// It asks GitHub for the newest release, downloads the zip for your game layer, checks it against the release's SHA-256 list,
// unpacks it and runs the release's own install.bat on it. Nothing else is touched.
using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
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

    internal sealed class MainForm : Form
    {
        const string Repo = "ArizakiDev/Kerosene-Optimized";
        const string Page = "https://github.com/" + Repo + "/releases/latest";

        readonly Label installedLabel = new Label();
        readonly Label latestLabel = new Label();
        readonly RadioButton larpRadio = new RadioButton();
        readonly RadioButton victoryRadio = new RadioButton();
        readonly TextBox folderBox = new TextBox();
        readonly Button browseButton = new Button();
        readonly Button installButton = new Button();
        readonly Button checkButton = new Button();
        readonly Button openButton = new Button();
        readonly Button pageButton = new Button();
        readonly ProgressBar progress = new ProgressBar();
        readonly TextBox log = new TextBox();

        string latestTag = "";
        Dictionary<string, string> assets = new Dictionary<string, string>();
        volatile bool busy;

        public MainForm()
        {
            Text = "Kerosene Launcher";
            ClientSize = new Size(560, 470);
            FormBorderStyle = FormBorderStyle.FixedSingle;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            BackColor = Color.FromArgb(18, 16, 26);
            ForeColor = Color.White;
            Font = new Font("Segoe UI", 9f);

            var title = new Label { Text = "KEROSENE", Font = new Font("Segoe UI", 22f, FontStyle.Bold), Left = 18, Top = 10, Width = 400, Height = 44, ForeColor = Color.FromArgb(255, 140, 60) };
            var sub = new Label { Text = "Optimized edition, by ArizakiDev", Left = 22, Top = 54, Width = 400, Height = 20, ForeColor = Color.Silver };
            installedLabel.SetBounds(22, 86, 520, 20);
            latestLabel.SetBounds(22, 108, 520, 20);

            var which = new Label { Text = "Your game layer:", Left = 22, Top = 140, Width = 120, Height = 20 };
            larpRadio.Text = "larp, Vodka, Nerr, MiniXS and other larp forks";
            larpRadio.SetBounds(40, 162, 400, 22);
            larpRadio.Checked = true;
            victoryRadio.Text = "VIctory, foxhound, darner";
            victoryRadio.SetBounds(40, 184, 400, 22);

            var folderLabel = new Label { Text = "Game folder (leave empty to let the installer find it):", Left = 22, Top = 216, Width = 400, Height = 20 };
            folderBox.SetBounds(22, 238, 440, 24);
            browseButton.Text = "Browse...";
            browseButton.SetBounds(470, 237, 70, 26);
            browseButton.Click += (s, e) =>
            {
                using (var d = new FolderBrowserDialog())
                {
                    d.Description = "The folder you start the game from (the one with larp.exe, vodka.exe, darner.exe...)";
                    if (d.ShowDialog(this) == DialogResult.OK) folderBox.Text = d.SelectedPath;
                }
            };

            installButton.Text = "Install / Update";
            installButton.SetBounds(22, 276, 150, 34);
            installButton.Enabled = false;
            installButton.Click += (s, e) => StartInstall();
            checkButton.Text = "Check again";
            checkButton.SetBounds(180, 276, 110, 34);
            checkButton.Click += (s, e) => CheckAsync();
            openButton.Text = "Open Kerosene folder";
            openButton.SetBounds(298, 276, 140, 34);
            openButton.Click += (s, e) => OpenInstalled();
            pageButton.Text = "Release page";
            pageButton.SetBounds(446, 276, 94, 34);
            pageButton.Click += (s, e) => Process.Start(Page);
            foreach (var b in new[] { browseButton, installButton, checkButton, openButton, pageButton })
            {
                b.FlatStyle = FlatStyle.Flat;
                b.BackColor = Color.FromArgb(48, 40, 70);
                b.ForeColor = Color.White;
                b.FlatAppearance.BorderColor = Color.FromArgb(255, 140, 60);
            }
            installButton.BackColor = Color.FromArgb(255, 120, 40);
            installButton.ForeColor = Color.Black;

            progress.SetBounds(22, 322, 518, 14);
            log.SetBounds(22, 346, 518, 108);
            log.Multiline = true;
            log.ReadOnly = true;
            log.ScrollBars = ScrollBars.Vertical;
            log.BackColor = Color.FromArgb(10, 9, 16);
            log.ForeColor = Color.Gainsboro;
            log.Font = new Font("Consolas", 8.5f);

            Controls.AddRange(new Control[] { title, sub, installedLabel, latestLabel, which, larpRadio, victoryRadio, folderLabel,
                folderBox, browseButton, installButton, checkButton, openButton, pageButton, progress, log });

            Load += (s, e) => { ShowInstalled(); CheckAsync(); };
        }

        void Log(string text)
        {
            if (InvokeRequired) { BeginInvoke((Action)(() => Log(text))); return; }
            log.AppendText(text + "\r\n");
        }

        void UI(Action a) { if (InvokeRequired) BeginInvoke(a); else a(); }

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
            installedLabel.Text = best != null ? "Installed: Kerosene " + best : "Installed: nothing found yet";
            installedLabel.ForeColor = best != null ? Color.LightGreen : Color.Silver;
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
            installButton.Enabled = false;
            latestLabel.Text = "Latest: checking...";
            latestLabel.ForeColor = Color.Silver;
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
                        latestLabel.Text = "Latest: Kerosene " + latestTag.TrimStart('v');
                        latestLabel.ForeColor = Color.White;
                        installButton.Enabled = true;
                        ShowInstalled();
                    });
                }
                catch (Exception ex)
                {
                    UI(() => { latestLabel.Text = "Latest: can't reach GitHub (" + ex.Message + ")"; latestLabel.ForeColor = Color.Salmon; });
                }
            });
        }

        // ---- install ----

        void StartInstall()
        {
            if (busy || latestTag.Length == 0) return;
            string layer = larpRadio.Checked ? "larp" : "victory-darner";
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
            installButton.Enabled = false;
            string zipUrl = assets[zipName];
            string sumsUrl = sumsName != null ? assets[sumsName] : null;
            ThreadPool.QueueUserWorkItem(_ =>
            {
                string work = Path.Combine(Path.GetTempPath(), "KeroseneLauncher-" + Guid.NewGuid().ToString("N").Substring(0, 8));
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
                        Log(p.ExitCode == 0 ? "Done." : "The installer stopped (code " + p.ExitCode + "). Read the lines above; INSTALL.txt in the zip has the manual steps.");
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
                    UI(() => { installButton.Enabled = true; progress.Value = 0; ShowInstalled(); });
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
                int n;
                while ((n = input.Read(buf, 0, buf.Length)) > 0)
                {
                    output.Write(buf, 0, n);
                    done += n;
                    if (total > 0) { int pct = (int)(done * 100 / total); UI(() => progress.Value = Math.Min(100, pct)); }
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
