// OneeVorteX setup: builds the port on the player's own PC, from their own disc. The port can't be
// shared as an exe (the recompiled code is a translation of the game), so this sets up what the
// build needs and runs it: Git and Visual Studio 2026 with the C++ tools and Clang (installed with
// winget when missing), the OneeVorteX source, the patched ReXGlue SDK (build-sdk.ps1), the game
// files from the disc image (rexglue vfs dump), the game build (build.ps1) and the options in
// onechanbara.toml. Built by build.bat with the .NET Framework 4 C# compiler that ships with Windows.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Windows.Forms;

[assembly: System.Reflection.AssemblyTitle("OneeVorteX Setup")]
[assembly: System.Reflection.AssemblyDescription("Builds the OneeVorteX PC port from your own game disc")]
[assembly: System.Reflection.AssemblyProduct("OneeVorteX")]
[assembly: System.Reflection.AssemblyCompany("OneeVorteX project")]
[assembly: System.Reflection.AssemblyCopyright("MIT License, github.com/d4rksp4rt4n/OneeVorteX")]
[assembly: System.Reflection.AssemblyVersion(Setup.Version + ".0.0")]
[assembly: System.Reflection.AssemblyFileVersion(Setup.Version + ".0.0")]
[assembly: System.Reflection.AssemblyInformationalVersion(Setup.Version)]


// A CheckBox drawn as a switch (rounded track, knob right and accent red when on). Keyboard, focus and
// accessibility stay the CheckBox's own.
class Toggle : CheckBox
{
    public Toggle()
    {
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer, true);
        Height = 26; Cursor = Cursors.Hand;
    }
    bool hot;
    protected override void OnMouseEnter(EventArgs e) { hot = true; Invalidate(); base.OnMouseEnter(e); }
    protected override void OnMouseLeave(EventArgs e) { hot = false; Invalidate(); base.OnMouseLeave(e); }
    protected override void OnCheckedChanged(EventArgs e) { Invalidate(); base.OnCheckedChanged(e); }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        g.Clear(Parent.BackColor);
        g.SmoothingMode = System.Drawing.Drawing2D.SmoothingMode.AntiAlias;
        const int w = 34, h = 18;
        int x = 2, y = (Height - h) / 2;
        using (var track = new System.Drawing.Drawing2D.GraphicsPath())
        {
            track.AddArc(x, y, h, h, 90, 180); track.AddArc(x + w - h, y, h, h, 270, 180); track.CloseFigure();
            Color on = Setup.Accent, off = Color.FromArgb(88, 82, 94);
            if (hot) { on = ControlPaint.Light(on, 0.2f); off = ControlPaint.Light(off, 0.2f); }
            if (!Enabled) { on = off = Color.FromArgb(60, 56, 64); }
            using (var b = new SolidBrush(Checked ? on : off)) g.FillPath(b, track);
        }
        int k = h - 6;
        using (var b = new SolidBrush(Setup.Fg)) g.FillEllipse(b, Checked ? x + w - k - 3 : x + 3, y + 3, k, k);
        var text = new Rectangle(x + w + 8, 0, Width - x - w - 8, Height);
        TextRenderer.DrawText(g, Text, Font, text, Enabled ? ForeColor : Setup.Dim,
                              TextFormatFlags.VerticalCenter | TextFormatFlags.EndEllipsis | TextFormatFlags.NoPrefix);
        if (Focused && ShowFocusCues)
        {
            var s = TextRenderer.MeasureText(g, Text, Font, text.Size, TextFormatFlags.NoPrefix);
            ControlPaint.DrawFocusRectangle(g, new Rectangle(text.X - 2, (Height - s.Height) / 2 - 1, s.Width + 4, s.Height + 2));
        }
    }
}

class Setup : Form
{
    public const string Version = "1.1";
    const string RepoUrl = "https://github.com/d4rksp4rt4n/OneeVorteX.git";
    // SHA-1 of the supported default.xex after its header (the header differs between dumps).
    const string XexImageSha1 = "CB2CED07372D5F55745F4666B7D5F073B2A948ED";
    static readonly string[] VsComponents = {
        "Microsoft.VisualStudio.Component.VC.Tools.x86.x64", "Microsoft.VisualStudio.Component.VC.Llvm.Clang",
        "Microsoft.VisualStudio.Component.VC.CMake.Project", "Microsoft.VisualStudio.Component.Windows11SDK.26100" };
    const long NeededBytes = 20L << 30;  // disc files, SDK and game builds

    public static readonly Color Bg = Color.FromArgb(24, 20, 27), Card = Color.FromArgb(36, 31, 40),
        Fg = Color.FromArgb(234, 228, 238), Dim = Color.FromArgb(150, 142, 158), Accent = Color.FromArgb(196, 30, 46),
        Good = Color.FromArgb(110, 200, 120);

    // Where things go: <root>\OneeVorteX (source), <root>\tools (SDK), <root>\default.xex and Media (game).
    // Run from the source's setup folder, the root is the folder above the source.
    string root, repo;
    readonly bool inRepo;
    string Sdk { get { return Path.Combine(root, @"tools\rexglue-src\out\install\win-amd64\bin\rexglue.exe"); } }
    string Xex { get { return Path.Combine(root, "default.xex"); } }
    string Media { get { return Path.Combine(root, "Media"); } }
    string GameExe { get { return Path.Combine(repo, @"out\build\win-amd64\RelWithDebInfo\onechanbara.exe"); } }
    string ConfigFile { get { return Path.Combine(Path.GetDirectoryName(GameExe), "onechanbara.toml"); } }

    readonly TextBox rootBox = new TextBox(), isoBox = new TextBox(), log = new TextBox();
    readonly Label tools = new Label(), source = new Label(), sdk = new Label(), game = new Label(), build = new Label();
    readonly RadioButton[] scale = { new RadioButton(), new RadioButton(), new RadioButton() };
    readonly ComboBox filter = new ComboBox();
    readonly Toggle mips = new Toggle(), vsync = new Toggle(), fullscreen = new Toggle(), spacing = new Toggle(), keyboard = new Toggle();
    readonly TextBox dlcBox = new TextBox();
    readonly ListBox dlcList = new ListBox();
    readonly Button installDlc = new Button();
    const int HeaderHeight = 176;
    static readonly Image Banner = LoadImage("banner.jpg"), Logo = LoadImage("logo.png");
    readonly Button installTools = new Button(), runSetup = new Button(), play = new Button(), browseRoot = new Button();
    readonly LinkLabel gameLauncher = new LinkLabel();
    volatile bool busy;

    [STAThread]
    static void Main() { Application.EnableVisualStyles(); Application.Run(new Setup()); }

    Setup()
    {
        string here = Application.StartupPath, up = Path.GetDirectoryName(here);
        inRepo = up != null && File.Exists(Path.Combine(up, "onechanbara_manifest.toml"));
        repo = inRepo ? up : Path.Combine(here, "OneeVorteX");
        root = inRepo ? Path.GetDirectoryName(up) : here;

        Text = "OneeVorteX setup " + Version;
        Font = new Font("Segoe UI", 9.5f); BackColor = Bg; ForeColor = Fg;
        FormBorderStyle = FormBorderStyle.FixedSingle; MaximizeBox = false; StartPosition = FormStartPosition.CenterScreen;
        try { Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath); } catch { }
        AutoScaleMode = AutoScaleMode.Dpi;
        ClientSize = new Size(720, 887);

        var header = new Panel { Location = Point.Empty, Size = new Size(720, HeaderHeight) };
        header.Paint += (s, e) => PaintHeader(e.Graphics, header.ClientRectangle);
        Controls.Add(header);
        int y = HeaderHeight + 10;

        y = Section("Folder", 18, y, 684);
        Place(rootBox, 18, y, 590); rootBox.Text = root; rootBox.ReadOnly = inRepo;
        Place(browseRoot, 616, y - 1, 86); browseRoot.Text = "Browse..."; Style(browseRoot, false);
        browseRoot.Click += delegate { PickFolder(); };
        rootBox.Leave += delegate { SetRoot(rootBox.Text); };
        y += 28;
        Note(inRepo ? "Running from the source folder: the game files and tools go next to it."
                    : "The source, the build tools and the game files go here (about 20 GB).", y);
        y += 28;

        y = Section("Build tools", 18, y, 684);
        Place(installTools, 18, y, 130); installTools.Text = "Install tools"; Style(installTools, false);
        installTools.Click += delegate { Start(InstallTools); };
        tools.AutoSize = false; tools.Location = new Point(158, y + 4); tools.Size = new Size(544, 22); Controls.Add(tools);
        y += 38;

        y = Section("Game", 18, y, 684);
        Place(isoBox, 18, y, 590);
        var browseIso = new Button(); Place(browseIso, 616, y - 1, 86); browseIso.Text = "Browse..."; Style(browseIso, false);
        browseIso.Click += delegate { PickIso(); };
        y += 30;
        y = Status(game, y);
        y = Status(source, y);
        y = Status(sdk, y);
        y = Status(build, y);
        y += 4;

        // Options (left) and DLC (right)
        int top = y, x2 = 372, w2 = 330;
        y = Section("Options", 18, top, 336);
        string[] names = { "720p", "1440p", "2160p" };
        for (int i = 0; i < 3; i++)
        {
            scale[i].Text = names[i]; scale[i].AutoSize = true; scale[i].ForeColor = Fg;
            scale[i].Location = new Point(18 + 76 * i, y); Controls.Add(scale[i]);
        }
        Controls.Add(new Label { Text = "render", ForeColor = Dim, AutoSize = true, Location = new Point(250, y + 2) });
        y += 30;
        filter.DropDownStyle = ComboBoxStyle.DropDownList; filter.FlatStyle = FlatStyle.Flat;
        filter.BackColor = Card; filter.ForeColor = Fg;
        filter.Items.AddRange(new object[] { "Game default", "Off", "1x", "2x", "4x", "8x", "16x" });
        Place(filter, 18, y, 120);
        Controls.Add(new Label { Text = "texture filtering", ForeColor = Dim, AutoSize = true, Location = new Point(146, y + 3) });
        y += 32;
        mips.Text = "Generate missing mipmaps"; Place(mips, 18, y, 330); y += 27;
        spacing.Text = "Proportional text spacing"; Place(spacing, 18, y, 330); y += 27;
        keyboard.Text = "Keyboard as controller"; Place(keyboard, 18, y, 330); y += 27;
        vsync.Text = "VSync"; Place(vsync, 18, y, 330); y += 27;
        fullscreen.Text = "Fullscreen"; Place(fullscreen, 18, y, 330); y += 27;
        int bottom = y;

        y = Section("DLC", x2, top, w2);
        Place(dlcBox, x2, y, w2 - 94);
        var browseDlc = new Button(); Place(browseDlc, x2 + w2 - 86, y - 1, 86); browseDlc.Text = "Browse..."; Style(browseDlc, false);
        browseDlc.Click += delegate { PickDlc(); };
        dlcBox.Leave += delegate { ScanDlc(); };
        y += 30;
        dlcList.BackColor = Card; dlcList.ForeColor = Fg; dlcList.BorderStyle = BorderStyle.None;
        dlcList.IntegralHeight = false; dlcList.SelectionMode = SelectionMode.None;
        Place(dlcList, x2, y, w2); dlcList.Height = bottom - y - 34;
        y = bottom - 30;
        Place(installDlc, x2, y, 120); installDlc.Text = "Install DLC"; Style(installDlc, false);
        installDlc.Click += delegate { Start(InstallDlc); };
        y = Math.Max(bottom, y + 30) + 12;

        Place(runSetup, 18, y, 160); runSetup.Text = "Set up and build"; Style(runSetup, true); runSetup.Height = 34;
        runSetup.Click += delegate { Start(SetUp); };
        Place(play, 186, y, 110); play.Text = "Play"; Style(play, true); play.Height = 34;
        play.Click += delegate { Play(); };
        gameLauncher.Text = "Game launcher"; gameLauncher.AutoSize = true; gameLauncher.LinkColor = Fg;
        gameLauncher.ActiveLinkColor = Accent; gameLauncher.Location = new Point(312, y + 8);
        gameLauncher.LinkClicked += delegate { Launch(""); };
        Controls.Add(gameLauncher);
        y += 46;

        log.Multiline = true; log.ReadOnly = true; log.ScrollBars = ScrollBars.Vertical; log.WordWrap = true;
        log.BackColor = Color.FromArgb(16, 13, 18); log.ForeColor = Color.FromArgb(200, 194, 206);
        log.BorderStyle = BorderStyle.None; log.Font = new Font("Consolas", 8.5f);
        Place(log, 18, y, 684); log.Height = ClientSize.Height - y - 14;

        try
        {
            string dlcGuess = Directory.GetDirectories(root).FirstOrDefault(
                d => Path.GetFileName(d).IndexOf("DLC", StringComparison.OrdinalIgnoreCase) >= 0);
            if (dlcGuess != null) dlcBox.Text = dlcGuess;
        }
        catch { }
        ScanDlc();
        LoadOptions();
        Refresh2();
        FormClosing += (s, e) =>
        {
            if (busy && MessageBox.Show(this, "A step is still running. Quit anyway?", Text, MessageBoxButtons.YesNo,
                                        MessageBoxIcon.Warning) != DialogResult.Yes) e.Cancel = true;
        };
    }

    // ---- layout helpers ----
    void Place(Control c, int x, int y, int w)
    {
        c.Location = new Point(x, y); c.Width = w;
        var t = c as TextBox;
        if (t != null && !t.Multiline) { t.BackColor = Card; t.ForeColor = Fg; t.BorderStyle = BorderStyle.FixedSingle; }
        if (c is Toggle) c.ForeColor = Fg;
        Controls.Add(c);
    }
    int Section(string name, int x, int y, int w)
    {
        Controls.Add(new Label { Text = name.ToUpperInvariant(), Font = new Font("Segoe UI Semibold", 9f), ForeColor = Accent,
                                 AutoSize = true, Location = new Point(x, y) });
        Controls.Add(new Label { BackColor = Color.FromArgb(60, 50, 64), Location = new Point(x, y + 20), Size = new Size(w, 1) });
        return y + 28;
    }
    static Image LoadImage(string name)
    {
        try { using (var st = typeof(Setup).Assembly.GetManifestResourceStream(name)) return st == null ? null : Image.FromStream(st); }
        catch { return null; }
    }
    // The banner (cropped to the header, its top kept) fading into the window, the logo on its right.
    void PaintHeader(Graphics g, Rectangle r)
    {
        g.Clear(Bg);
        g.InterpolationMode = System.Drawing.Drawing2D.InterpolationMode.HighQualityBicubic;
        if (Banner != null)
        {
            float scale = (float)r.Width / Banner.Width;
            float srcH = r.Height / scale;
            g.DrawImage(Banner, r, new RectangleF(0, (Banner.Height - srcH) * 0.35f, Banner.Width, srcH), GraphicsUnit.Pixel);
        }
        var fade = new Rectangle(r.X, r.Bottom - 60, r.Width, 61);
        using (var b = new System.Drawing.Drawing2D.LinearGradientBrush(fade, Color.FromArgb(0, Bg), Bg, 90f)) g.FillRectangle(b, fade);
        if (Logo != null)
        {
            int h = r.Height + 30, w = h * Logo.Width / Logo.Height;
            g.DrawImage(Logo, new Rectangle(r.Right - w + 4, r.Y - 22, w, h));
        }
    }
    int Status(Label l, int y)
    {
        l.AutoSize = false; l.Location = new Point(18, y); l.Size = new Size(684, 22); l.ForeColor = Dim;
        Controls.Add(l);
        return y + 24;
    }
    void Note(string text, int y, int x = 18)
    {
        Controls.Add(new Label { Text = text, ForeColor = Dim, AutoSize = true, Location = new Point(x, y) });
    }
    static void Style(Button b, bool primary)
    {
        b.FlatStyle = FlatStyle.Flat; b.Height = 27; b.Cursor = Cursors.Hand;
        b.BackColor = primary ? Accent : Card; b.ForeColor = Fg;
        b.FlatAppearance.BorderColor = primary ? Accent : Color.FromArgb(76, 68, 82);
        b.FlatAppearance.MouseOverBackColor = primary ? ControlPaint.Light(Accent, 0.15f) : Color.FromArgb(52, 46, 58);
    }
    static void Mark(Label l, bool ok, string text)
    {
        l.Text = (ok ? "\u2714  " : "\u2716  ") + text;
        l.ForeColor = ok ? Good : Dim;
    }

    // ---- state ----
    void SetRoot(string path)
    {
        if (inRepo || string.IsNullOrWhiteSpace(path)) return;
        try { root = Path.GetFullPath(path.Trim()); } catch { return; }
        repo = Path.Combine(root, "OneeVorteX");
        rootBox.Text = root;
        LoadOptions();
        Refresh2();
    }
    void PickFolder()
    {
        using (var d = new FolderBrowserDialog { SelectedPath = root, Description = "Folder for OneeVorteX" })
            if (d.ShowDialog(this) == DialogResult.OK) SetRoot(d.SelectedPath);
    }
    void PickIso()
    {
        using (var d = new OpenFileDialog { Filter = "Disc image (*.iso)|*.iso|All files (*.*)|*.*", Title = "Your Onechanbara: Bikini Samurai Squad disc image" })
            if (d.ShowDialog(this) == DialogResult.OK) isoBox.Text = d.FileName;
    }

    static string FindOnPath(string exe, params string[] extra)
    {
        var dirs = (Environment.GetEnvironmentVariable("PATH") ?? "").Split(';').Concat(extra);
        foreach (var d in dirs)
        {
            try { var p = Path.Combine(d.Trim().Trim('"'), exe); if (d.Trim().Length > 0 && File.Exists(p)) return p; }
            catch { }
        }
        return null;
    }
    static string Git()
    {
        string pf = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles);
        return FindOnPath("git.exe", Path.Combine(pf, @"Git\cmd"));
    }
    static string VsWhere()
    {
        string p = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), @"Microsoft Visual Studio\Installer\vswhere.exe");
        return File.Exists(p) ? p : null;
    }
    // The newest Visual Studio 2026 or later, with every component the build needs when `complete`.
    static string FindVs(bool complete)
    {
        string vw = VsWhere();
        if (vw == null) return null;
        string args = "-latest -products * -version [18.0, -property installationPath";
        if (complete) args += " -requires " + string.Join(" ", VsComponents);
        string output;
        if (RunCapture(vw, args, out output) != 0) return null;
        string path = output.Split('\n').Select(s => s.Trim()).FirstOrDefault(s => s.Length > 0);
        return path != null && Directory.Exists(path) ? path : null;
    }

    bool GameReady() { return File.Exists(Xex) && Directory.Exists(Media) && XexSupported(Xex); }
    static bool XexSupported(string path)
    {
        try
        {
            byte[] b = File.ReadAllBytes(path);
            if (b.Length < 16 || b[0] != 'X' || b[1] != 'E' || b[2] != 'X' || b[3] != '2') return false;
            int header = b[8] << 24 | b[9] << 16 | b[10] << 8 | b[11];
            if (header <= 0 || header >= b.Length) return false;
            using (var sha = SHA1.Create())
                return BitConverter.ToString(sha.ComputeHash(b, header, b.Length - header)).Replace("-", "") == XexImageSha1;
        }
        catch { return false; }
    }

    // Updates the checklist and buttons (UI thread).
    void Refresh2()
    {
        bool git = Git() != null, vs = FindVs(true) != null;
        Mark(tools, git && vs, git && vs ? "Git and Visual Studio 2026 with C++ and Clang are installed"
             : "Missing: " + string.Join(", ", new[] { git ? null : "Git", vs ? null : "Visual Studio 2026 with C++ and Clang" }.Where(s => s != null)));
        bool game_ok = GameReady();
        Mark(game, game_ok, game_ok ? "Game files ready (" + root + @"\default.xex, Media)"
             : "Game files: choose your disc image above; it is checked and extracted when you set up");
        bool src = File.Exists(Path.Combine(repo, "onechanbara_manifest.toml"));
        Mark(source, src, src ? "Source: " + repo : "Source: downloaded when you set up");
        bool sdk_ok = File.Exists(Sdk);
        Mark(sdk, sdk_ok, sdk_ok ? "ReXGlue SDK built" : "ReXGlue SDK: built when you set up (first time, about 10 minutes)");
        bool built = File.Exists(GameExe);
        Mark(build, built, built ? "Game built: " + GameExe : "Game: built when you set up (first time, 10 to 30 minutes)");
        installTools.Enabled = !busy && !(git && vs);
        runSetup.Enabled = !busy;
        play.Enabled = gameLauncher.Enabled = !busy && built && game_ok;
        browseRoot.Enabled = !busy && !inRepo;
        installDlc.Enabled = !busy && built && File.Exists(Sdk) && packages.Any(k => k.State == DlcState.New);
    }

    // ---- running things ----
    void Log(string line)
    {
        if (line == null) return;
        if (InvokeRequired) { BeginInvoke(new Action<string>(Log), line); return; }
        if (log.TextLength > 400000) log.Text = log.Text.Substring(200000);
        log.AppendText(line + Environment.NewLine);
    }

    void Start(Func<bool> job)
    {
        if (busy) return;
        busy = true; Refresh2();
        var t = new Thread(() =>
        {
            bool ok = false;
            try { ok = job(); }
            catch (Exception e) { Log("Error: " + e.Message); }
            BeginInvoke(new Action(() =>
            {
                busy = false; Refresh2();
                Log(ok ? "Done." : "Stopped: see the messages above.");
            }));
        });
        t.IsBackground = true;
        t.Start();
    }

    static int RunCapture(string file, string args, out string output)
    {
        var psi = new ProcessStartInfo(file, args) { UseShellExecute = false, CreateNoWindow = true, RedirectStandardOutput = true };
        using (var p = Process.Start(psi))
        {
            output = p.StandardOutput.ReadToEnd();
            p.WaitForExit();
            return p.ExitCode;
        }
    }

    // Runs a console program, its output going to the log; returns its exit code.
    int Run(string file, string args, string dir)
    {
        Log("> " + Path.GetFileName(file) + " " + args);
        var psi = new ProcessStartInfo(file, args)
        {
            UseShellExecute = false, CreateNoWindow = true, WorkingDirectory = dir,
            RedirectStandardOutput = true, RedirectStandardError = true
        };
        string git = Git();  // a Git installed by this run isn't on our PATH yet
        if (git != null) psi.EnvironmentVariables["PATH"] = Path.GetDirectoryName(git) + ";" + psi.EnvironmentVariables["PATH"];
        using (var p = new Process { StartInfo = psi })
        {
            p.OutputDataReceived += (s, e) => Log(e.Data);
            p.ErrorDataReceived += (s, e) => Log(e.Data);
            p.Start();
            p.BeginOutputReadLine(); p.BeginErrorReadLine();
            p.WaitForExit();
            return p.ExitCode;
        }
    }
    int RunScript(string script, string args)
    {
        return Run("powershell.exe", "-NoProfile -ExecutionPolicy Bypass -File \"" + Path.Combine(repo, script) + "\" " + args, repo);
    }
    // Runs a program as administrator (Windows asks); returns its exit code, or -1 if refused.
    int RunElevated(string file, string args)
    {
        Log("> " + Path.GetFileName(file) + " " + args + "   (as administrator)");
        try
        {
            using (var p = Process.Start(new ProcessStartInfo(file, args) { UseShellExecute = true, Verb = "runas" }))
            {
                p.WaitForExit();
                return p.ExitCode;
            }
        }
        catch (Win32Exception) { Log("Not allowed."); return -1; }
    }

    // ---- steps ----
    bool InstallTools()
    {
        if (FindOnPath("winget.exe", Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.LocalApplicationData), @"Microsoft\WindowsApps")) == null)
        {
            Log("winget isn't available. Install \"App Installer\" from the Microsoft Store, or install Git and Visual Studio Build Tools 2026 yourself.");
            return false;
        }
        const string Agree = " --exact --source winget --accept-package-agreements --accept-source-agreements";
        if (Git() == null)
        {
            Log("Installing Git...");
            if (Run("winget", "install --id Git.Git" + Agree, root) != 0 && Git() == null) return false;
        }
        if (FindVs(true) == null)
        {
            string adds = string.Join(" ", VsComponents.Select(c => "--add " + c));
            string existing = FindVs(false);
            if (existing != null)
            {
                Log("Adding the C++ tools and Clang to " + existing + "...");
                string installer = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), @"Microsoft Visual Studio\Installer\setup.exe");
                int code = RunElevated(installer, "modify --installPath \"" + existing + "\" " + adds + " --passive --norestart");
                if (code != 0 && code != 3010) { Log("The Visual Studio Installer stopped (" + code + ")."); return false; }
            }
            else
            {
                Log("Installing Visual Studio Build Tools 2026 (several GB, it takes a while)...");
                int code = Run("winget", "install --id Microsoft.VisualStudio.BuildTools" + Agree +
                               " --override \"--wait --passive --norestart --add Microsoft.VisualStudio.Workload.VCTools " + adds + "\"", root);
                if (code != 0 && FindVs(true) == null) { Log("winget stopped (" + code + ")."); return false; }
            }
            if (FindVs(true) == null) { Log("Visual Studio still lacks a component; a restart of Windows may be needed."); return false; }
        }
        Log("Build tools are ready.");
        return true;
    }

    bool SetUp()
    {
        if (Git() == null || FindVs(true) == null) { Log("Install the build tools first (Install tools)."); return false; }
        Directory.CreateDirectory(root);
        var drive = new DriveInfo(Path.GetPathRoot(root));
        if (!File.Exists(GameExe) && drive.AvailableFreeSpace < NeededBytes)
            Log("Warning: " + drive.Name + " has " + (drive.AvailableFreeSpace >> 30) + " GB free; the setup needs about 20 GB.");

        // Source
        if (!File.Exists(Path.Combine(repo, "onechanbara_manifest.toml")))
        {
            if (Directory.Exists(repo) && Directory.EnumerateFileSystemEntries(repo).Any())
            { Log(repo + " exists but isn't the OneeVorteX source. Move it away or pick another folder."); return false; }
            Log("Downloading the OneeVorteX source...");
            if (Run(Git(), "clone " + RepoUrl + " \"" + repo + "\"", root) != 0) return false;
        }
        else if (!inRepo)
        {
            Log("Updating the source...");
            if (Run(Git(), "-C \"" + repo + "\" pull --ff-only", root) != 0) Log("Couldn't update the source; building the one there.");
        }

        // SDK
        if (!File.Exists(Sdk))
        {
            Log("Building the ReXGlue SDK...");
            if (RunScript("build-sdk.ps1", "") != 0 || !File.Exists(Sdk)) return false;
        }

        // Game files
        if (!GameReady() && !ExtractGame()) return false;

        // Game
        Log("Building the game...");
        if (RunScript("build.ps1", "relwithdebinfo") != 0 || !File.Exists(GameExe)) return false;

        string error = null;
        Invoke(new Action(() => error = SaveOptions()));
        if (error != null) { Log(error); return false; }
        Invoke(new Action(ScanDlc));
        Log("Ready: press Play.");
        return true;
    }

    bool ExtractGame()
    {
        string iso = null;
        Invoke(new Action(() => iso = isoBox.Text.Trim()));
        if (string.IsNullOrEmpty(iso) || !File.Exists(iso)) { Log("Choose your disc image (.iso) under Game."); return false; }
        string temp = Path.Combine(root, "_disc");
        if (Directory.Exists(temp)) Directory.Delete(temp, true);
        Log("Extracting the disc image...");
        if (Run(Sdk, "vfs dump \"" + iso + "\" \"" + temp + "\"", root) != 0) return false;
        string xex = Path.Combine(temp, "default.xex");
        if (!File.Exists(xex) || !Directory.Exists(Path.Combine(temp, "Media")))
        { Log("That image has no default.xex and Media: is it the game disc?"); Directory.Delete(temp, true); return false; }
        if (!XexSupported(xex))
        { Log("This disc isn't the supported release (Onechanbara: Bikini Samurai Squad, Xbox 360, title 445007EA)."); Directory.Delete(temp, true); return false; }
        File.Copy(xex, Xex, true);
        MoveTree(Path.Combine(temp, "Media"), Media);
        Directory.Delete(temp, true);
        Log("Game files are in " + root + ".");
        return true;
    }
    static void MoveTree(string from, string to)
    {
        Directory.CreateDirectory(to);
        foreach (var f in Directory.GetFiles(from))
        {
            string dest = Path.Combine(to, Path.GetFileName(f));
            if (File.Exists(dest)) File.Delete(dest);
            File.Move(f, dest);
        }
        foreach (var d in Directory.GetDirectories(from)) MoveTree(d, Path.Combine(to, Path.GetFileName(d)));
    }


    // ---- DLC: the game's content packages (STFS), extracted for the game into
    // <game>\user\0000000000000000\445007EA\00000002\<package file name>, as the game's launcher does ----
    enum DlcState { New, Installed, InBundle }
    class Package { public string File, Name; public DlcState State; }
    readonly List<Package> packages = new List<Package>();
    const uint TitleId = 0x445007EA;
    // The "Single Pack" bundle holds every pack; installing both lists each item twice.
    const string Bundle = "0E41D24F6DF2392835CE40B32CE630F900222C0444";
    string ContentDir { get { return Path.Combine(Path.GetDirectoryName(GameExe), @"user\0000000000000000\445007EA\00000002"); } }

    void PickDlc()
    {
        using (var d = new FolderBrowserDialog { SelectedPath = dlcBox.Text, Description = "Folder with your DLC packages" })
            if (d.ShowDialog(this) == DialogResult.OK) { dlcBox.Text = d.SelectedPath; ScanDlc(); }
    }

    // A marketplace content package of this game: its display name, or null.
    static string PackageName(string path)
    {
        try
        {
            var b = new byte[0x412 + 256];
            using (var f = File.OpenRead(path))
            {
                if (f.Length < b.Length || f.Read(b, 0, b.Length) != b.Length) return null;
            }
            string magic = Encoding.ASCII.GetString(b, 0, 4);
            if (magic != "LIVE" && magic != "PIRS" && magic != "CON ") return null;
            Func<int, uint> be32 = o => (uint)(b[o] << 24 | b[o + 1] << 16 | b[o + 2] << 8 | b[o + 3]);
            if (be32(0x360) != TitleId || be32(0x344) != 2) return null;  // 2: marketplace content
            string name = Encoding.BigEndianUnicode.GetString(b, 0x411, 256);
            int nul = name.IndexOf('\0');
            return (nul >= 0 ? name.Substring(0, nul) : name).Trim();
        }
        catch { return null; }
    }

    void ScanDlc()
    {
        packages.Clear();
        string dir = dlcBox.Text.Trim();
        if (dir.Length > 0 && Directory.Exists(dir))
        {
            foreach (var f in Directory.EnumerateFiles(dir, "*", SearchOption.AllDirectories))
            {
                string name = PackageName(f);
                if (name != null && !packages.Any(k => Path.GetFileName(k.File) == Path.GetFileName(f)))
                    packages.Add(new Package { File = f, Name = name.Length > 0 ? name : Path.GetFileName(f) });
            }
        }
        bool bundle = packages.Any(k => Path.GetFileName(k.File) == Bundle) || Directory.Exists(Path.Combine(ContentDir, Bundle));
        foreach (var k in packages)
        {
            string id = Path.GetFileName(k.File);
            k.State = Directory.Exists(Path.Combine(ContentDir, id)) ? DlcState.Installed
                    : bundle && id != Bundle ? DlcState.InBundle : DlcState.New;
        }
        packages.Sort((a, b) => string.Compare(a.Name, b.Name, StringComparison.OrdinalIgnoreCase));
        dlcList.Items.Clear();
        foreach (var k in packages)
            dlcList.Items.Add((k.State == DlcState.Installed ? "\u2714 " : k.State == DlcState.InBundle ? "\u2013 " : "\u2022 ") + k.Name +
                              (k.State == DlcState.Installed ? "  (installed)" : k.State == DlcState.InBundle ? "  (in Single Pack)" : ""));
        if (packages.Count == 0)
            dlcList.Items.Add(dir.Length == 0 ? "Choose the folder with your DLC packages." : "No DLC packages of this game there.");
        else if (!File.Exists(GameExe))
            dlcList.Items.Add("They can be installed once the game is built.");
        Refresh2();
    }

    bool InstallDlc()
    {
        var todo = packages.Where(k => k.State == DlcState.New).ToList();
        Directory.CreateDirectory(ContentDir);
        foreach (var k in todo)
        {
            Log("Installing " + k.Name + "...");
            string dest = Path.Combine(ContentDir, Path.GetFileName(k.File));
            if (Run(Sdk, "vfs dump \"" + k.File + "\" \"" + dest + "\"", root) != 0)
            {
                try { if (Directory.Exists(dest)) Directory.Delete(dest, true); } catch { }
                Invoke(new Action(ScanDlc));
                return false;
            }
        }
        Invoke(new Action(ScanDlc));
        Log("DLC installed.");
        return true;
    }

    // ---- options (onechanbara.toml next to the game; the same settings as the game's own launcher) ----
    void LoadOptions()
    {
        var lines = File.Exists(ConfigFile) ? File.ReadAllLines(ConfigFile).ToList() : new List<string>();
        int s, a;
        if (!int.TryParse(Get(lines, "gpu", "resolution_scale_x"), out s)) s = 2;
        if (!int.TryParse(Get(lines, "gpu", "anisotropic_override"), out a)) a = 5;
        scale[Math.Max(1, Math.Min(3, s)) - 1].Checked = true;
        filter.SelectedIndex = Math.Max(-1, Math.Min(5, a)) + 1;
        mips.Checked = Get(lines, "gpu.xenos", "generate_missing_mips") != "false";
        vsync.Checked = Get(lines, "gpu", "vsync") != "false";
        fullscreen.Checked = Get(lines, "ui", "fullscreen") != "false";
        spacing.Checked = Get(lines, "onechanbara", "proportional_text") != "false";
        keyboard.Checked = Get(lines, "hid", "mnk_mode") == "true";
    }
    // Writes the options; returns an error message or null.
    string SaveOptions()
    {
        try
        {
            if (!File.Exists(GameExe)) return null;
            string template = Path.Combine(repo, @"config\onechanbara.toml");
            var lines = File.Exists(ConfigFile) ? File.ReadAllLines(ConfigFile).ToList()
                      : File.Exists(template) ? File.ReadAllLines(template).ToList() : new List<string>();
            string sc = (Array.FindIndex(scale, r => r.Checked) + 1).ToString();
            Set(lines, "gpu", "resolution_scale_x", sc);
            Set(lines, "gpu", "resolution_scale_y", sc);
            Set(lines, "gpu", "anisotropic_override", (filter.SelectedIndex - 1).ToString());
            Set(lines, "gpu", "vsync", vsync.Checked ? "true" : "false");
            Set(lines, "gpu.xenos", "generate_missing_mips", mips.Checked ? "true" : "false");
            Set(lines, "ui", "fullscreen", fullscreen.Checked ? "true" : "false");
            Set(lines, "onechanbara", "proportional_text", spacing.Checked ? "true" : "false");
            Set(lines, "hid", "mnk_mode", keyboard.Checked ? "true" : "false");
            Set(lines, "title", "game_root", "'" + root.Replace('\\', '/') + "'");
            File.WriteAllLines(ConfigFile, lines, new UTF8Encoding(false));
            return null;
        }
        catch (Exception e) { return "Couldn't save the options: " + e.Message; }
    }
    // [section] bounds in a TOML file: the header line and the line after the section.
    static int FindSection(List<string> lines, string section, out int end)
    {
        int start = -1; end = lines.Count;
        for (int i = 0; i < lines.Count; i++)
        {
            string t = lines[i].Trim();
            if (!t.StartsWith("[")) continue;
            if (start >= 0) { end = i; break; }
            if (t == "[" + section + "]") start = i;
        }
        return start;
    }
    static int FindKey(List<string> lines, string section, string key)
    {
        int end, start = FindSection(lines, section, out end);
        if (start < 0) return -1;
        for (int i = start + 1; i < end; i++)
        {
            string t = lines[i].Trim();
            if (t.StartsWith(key) && t.Substring(key.Length).TrimStart().StartsWith("=")) return i;
        }
        return -1;
    }
    static string Get(List<string> lines, string section, string key)
    {
        int i = FindKey(lines, section, key);
        if (i < 0) return null;
        string v = lines[i].Substring(lines[i].IndexOf('=') + 1).Trim();
        int hash = v.IndexOf(" #");
        if (hash >= 0) v = v.Substring(0, hash).Trim();
        return v.Trim('\'', '"');
    }
    static void Set(List<string> lines, string section, string key, string value)
    {
        int i = FindKey(lines, section, key);
        if (i >= 0)
        {
            string indent = lines[i].Substring(0, lines[i].Length - lines[i].TrimStart().Length);
            lines[i] = indent + key + " = " + value;
            return;
        }
        int end, start = FindSection(lines, section, out end);
        if (start < 0) { lines.Add(""); lines.Add("[" + section + "]"); lines.Add(key + " = " + value); return; }
        string ind = lines[start].Substring(0, lines[start].Length - lines[start].TrimStart().Length);
        lines.Insert(start + 1, ind + key + " = " + value);
    }

    void Play()
    {
        string error = SaveOptions();
        if (error != null) { Log(error); return; }
        Launch("--play");
    }
    void Launch(string args)
    {
        try { Process.Start(new ProcessStartInfo(GameExe, args) { WorkingDirectory = Path.GetDirectoryName(GameExe) }); }
        catch (Exception e) { Log("Couldn't start the game: " + e.Message); }
    }
}
