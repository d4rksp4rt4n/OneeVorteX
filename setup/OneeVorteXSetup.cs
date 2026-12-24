// OneeVorteX setup: builds the port on the player's own PC, from their own disc. The port can't be
// shared as an exe (the recompiled code is a translation of the game), so this sets up what the
// build needs and runs it: a portable toolchain (get-toolchain.ps1, built in) and the Visual C++
// runtime, the OneeVorteX source, the patched ReXGlue SDK (build-sdk.ps1), the game
// files from the disc image (rexglue vfs dump), the game build (build.ps1) and the options in
// onechanbara.toml. Built by build.bat with the .NET Framework 4 C# compiler that ships with Windows.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.Drawing;
using System.IO;
using System.Linq;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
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

// A flat button whose text stays readable when disabled: WinForms greys it into the dark background.
class FlatButton : Button
{
    public bool Primary;
    protected override void OnPaint(PaintEventArgs e)
    {
        if (Enabled) { base.OnPaint(e); return; }
        var r = new Rectangle(0, 0, Width - 1, Height - 1);
        e.Graphics.Clear(Parent.BackColor);
        using (var b = new SolidBrush(Primary ? Color.FromArgb(84, 32, 42) : Setup.Card)) e.Graphics.FillRectangle(b, r);
        using (var p = new Pen(Primary ? Color.FromArgb(84, 32, 42) : Color.FromArgb(60, 50, 64))) e.Graphics.DrawRectangle(p, r);
        TextRenderer.DrawText(e.Graphics, Text, Font, r, Setup.Dim, TextFormatFlags.HorizontalCenter | TextFormatFlags.VerticalCenter);
    }
}

// A sidebar entry: highlighted with an accent bar while its page is shown.
class NavButton : Button
{
    bool selected, hot;
    public bool Selected { get { return selected; } set { selected = value; Invalidate(); } }
    public NavButton()
    {
        SetStyle(ControlStyles.UserPaint | ControlStyles.AllPaintingInWmPaint | ControlStyles.OptimizedDoubleBuffer, true);
        Cursor = Cursors.Hand; TabStop = true;
    }
    protected override void OnMouseEnter(EventArgs e) { hot = true; Invalidate(); base.OnMouseEnter(e); }
    protected override void OnMouseLeave(EventArgs e) { hot = false; Invalidate(); base.OnMouseLeave(e); }
    protected override void OnPaint(PaintEventArgs e)
    {
        var g = e.Graphics;
        g.Clear(selected ? Setup.Card : hot ? Color.FromArgb(28, 24, 32) : Setup.SideBg);
        if (selected) using (var b = new SolidBrush(Setup.Accent)) g.FillRectangle(b, 0, 0, 4, Height);
        TextRenderer.DrawText(g, Text, Font, new Rectangle(22, 0, Width - 22, Height), selected ? Setup.Fg : Setup.Dim,
                              TextFormatFlags.VerticalCenter | TextFormatFlags.NoPrefix);
        if (Focused && ShowFocusCues) ControlPaint.DrawFocusRectangle(g, new Rectangle(6, 4, Width - 12, Height - 8));
    }
}

class Setup : Form
{
    public const string Version = "1.61";
    const string RepoUrl = "https://github.com/d4rksp4rt4n/OneeVorteX.git";
    // SHA-1 of the supported default.xex after its header (the header differs between dumps).
    const string XexImageSha1 = "CB2CED07372D5F55745F4666B7D5F073B2A948ED";
    const string MsLicense = "https://go.microsoft.com/fwlink/?LinkId=2086102";
    const long NeededBytes = 20L << 30;  // disc files, SDK and game builds

    public static readonly Color Bg = Color.FromArgb(24, 20, 27), Card = Color.FromArgb(36, 31, 40),
        Fg = Color.FromArgb(234, 228, 238), Dim = Color.FromArgb(150, 142, 158), Accent = Color.FromArgb(196, 30, 46),
        Good = Color.FromArgb(110, 200, 120);

    // Where things go: <root>\OneeVorteX (source), <root>\tools (SDK), <root>\default.xex and Media (game).
    // Run from the source's setup folder, the root is the folder above the source.
    string root, repo;
    readonly bool inRepo;
    string Toolchain { get { return Path.Combine(root, @"tools\toolchain"); } }
    string Sdk { get { return Path.Combine(root, @"tools\rexglue-src\out\install\win-amd64\bin\rexglue.exe"); } }
    string Xex { get { return Path.Combine(root, "default.xex"); } }
    string Media { get { return Path.Combine(root, "Media"); } }
    string GameExe { get { return Path.Combine(repo, @"out\build\win-amd64\RelWithDebInfo\onechanbara.exe"); } }
    string ConfigFile { get { return Path.Combine(Path.GetDirectoryName(GameExe), "onechanbara.toml"); } }

    readonly TextBox rootBox = new TextBox(), isoBox = new TextBox(), log = new TextBox();
    readonly Label tools = new Label(), source = new Label(), sdk = new Label(), game = new Label(), build = new Label();
    readonly RadioButton[] scale = { new RadioButton(), new RadioButton(), new RadioButton() };
    readonly ComboBox filter = new ComboBox(), upscale = new ComboBox(), sharp = new ComboBox(), aa = new ComboBox(), fov = new ComboBox(), camSpeed = new ComboBox();
    int fsrSharp = 90, casSharp = 0;  // percent; the combo shows the one of the chosen upscaler
    readonly Toggle mips = new Toggle(), vsync = new Toggle(), fullscreen = new Toggle(), spacing = new Toggle(), keyboard = new Toggle(), dof = new Toggle(), wideCam = new Toggle(), launcher = new Toggle();
    readonly TextBox dlcBox = new TextBox();
    readonly ListBox dlcList = new ListBox();
    readonly FlatButton installDlc = new FlatButton();
    static readonly Image Banner = LoadImage("banner.jpg"), Logo = LoadImage("logo.png");
    readonly FlatButton installTools = new FlatButton(), runSetup = new FlatButton(), play = new FlatButton(), browseRoot = new FlatButton();
    readonly LinkLabel gameLauncher = new LinkLabel(), shortcut = new LinkLabel();
    volatile bool busy;

    // RecompLauncher (and anyone without the window): --prepare sets up and builds, printing
    // "progress <0..1> <text>" lines; --play starts the built game and returns its exit code.
    static TextWriter cli;
    static readonly bool Launcher = Environment.GetEnvironmentVariable("RECOMPLAUNCHER") == "1";
    static bool acceptMs;

    [STAThread]
    static int Main(string[] args)
    {
        bool prepare = args.Contains("--prepare"), playCli = args.Contains("--play");
        if (!prepare && !playCli) { Application.EnableVisualStyles(); Application.Run(new Setup()); return 0; }
        cli = TextWriter.Synchronized(new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true });
        try { return prepare ? new Setup().Prepare(args) : new Setup().PlayAndWait(args.Where(a => a != "--play")); }
        catch (Exception e) { cli.WriteLine("Error: " + e.Message); return 1; }
    }
    static string Arg(string[] args, string name)
    {
        var a = args.FirstOrDefault(x => x.StartsWith(name + "="));
        return a == null ? null : a.Substring(name.Length + 1).Trim('"');
    }
    static void Progress(double at, string text)
    {
        if (cli != null) cli.WriteLine("progress " + at.ToString("0.00", System.Globalization.CultureInfo.InvariantCulture) + " " + text);
    }
    void Ui(Action a) { if (cli != null) a(); else Invoke(a); }

    // Written last by a prepare that worked, with the setup version: a new release builds again.
    string Marker { get { return Path.Combine(root, ".oneevortex-built"); } }
    int Prepare(string[] args)
    {
        acceptMs = args.Contains("--accept-microsoft-license");
        string disc = Arg(args, "--game");
        try { if (Directory.Exists(Path.Combine(root, "_disc"))) Directory.Delete(Path.Combine(root, "_disc"), true); } catch { }  // a stopped run's
        bool built = File.Exists(Marker) && File.ReadAllText(Marker).Trim() == Version && File.Exists(GameExe) && GameReady();
        if (!built)
        {
            File.Delete(Marker);
            if (!InstallTools() || !SetUp(disc)) return 1;
            File.WriteAllText(Marker, Version);
        }
        // DLC packages, one per argument: --dlc1=<file> and so on.
        packages.Clear();
        foreach (var a in args.Where(x => x.StartsWith("--dlc") && x.Contains("=")))
        {
            string id = a.Substring(2, a.IndexOf('=') - 2), f = Arg(args, "--" + id), name = PackageName(f);
            if (name == null) { cli.WriteLine("wrong-input " + id + " That isn't a DLC package of this game."); return 1; }
            packages.Add(new Package { File = f, Name = name.Length > 0 ? name : Path.GetFileName(f) });
        }
        MarkDlc();
        bool newDlc = packages.Any(k => k.State == DlcState.New);
        if (newDlc) { Progress(0.97, "Installing DLC"); if (!InstallDlc()) return 1; }
        Progress(1, built && !newDlc ? "Already built" : "Ready");
        return 0;
    }
    int PlayAndWait(IEnumerable<string> extra)
    {
        if (!File.Exists(GameExe)) { cli.WriteLine("The game isn't built yet: run the setup first."); return 1; }
        string error = SaveOptions();  // also points title.game_root here if the folder moved
        if (error != null) cli.WriteLine(error);
        var psi = new ProcessStartInfo(GameExe, string.Join(" ", new[] { "--play" }.Concat(extra.Select(a => "\"" + a + "\""))))
        { UseShellExecute = false, WorkingDirectory = Path.GetDirectoryName(GameExe) };
        using (var p = Process.Start(psi)) { p.WaitForExit(); return p.ExitCode; }
    }

    // Layout: a sidebar of pages on the left, the banner with the page's name on top, the page, and a
    // bar at the bottom with the latest message, Set up and build, and Play.
    const int W = 980, H = 620, Side = 210, HeaderH = 150, Bar = 64, PageW = W - Side, PageH = H - HeaderH - Bar, M = 24, CW = PageW - 2 * M;
    readonly Panel header = new Panel(), sidebar = new Panel(), bar = new Panel();
    readonly List<Panel> pages = new List<Panel>();
    readonly List<NavButton> nav = new List<NavButton>();
    readonly Label statusLine = new Label();
    Panel page, logPage;
    string pageTitle = "";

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
        ClientSize = new Size(W, H);

        sidebar.SetBounds(0, 0, Side, H); sidebar.BackColor = SideBg;
        sidebar.Paint += (s, e) => PaintSidebar(e.Graphics);
        Controls.Add(sidebar);
        header.SetBounds(Side, 0, PageW, HeaderH);
        header.Paint += (s, e) => PaintHeader(e.Graphics, header.ClientRectangle);
        Controls.Add(header);
        bar.SetBounds(Side, H - Bar, PageW, Bar); bar.BackColor = Bg;
        bar.Paint += (s, e) => { using (var p = new Pen(Line)) e.Graphics.DrawLine(p, 0, 0, PageW, 0); };
        Controls.Add(bar);

        // ---- Play ----
        NewPage("Play");
        int y = 14, x2 = M + CW / 2 + 16, w1 = CW / 2 - 16;
        y = Section("Display", M, y, w1);
        string[] names = { "720p", "1440p", "2160p" };
        for (int i = 0; i < 3; i++)
        {
            scale[i].Text = names[i]; scale[i].AutoSize = true; scale[i].ForeColor = Fg;
            scale[i].Location = new Point(M + 76 * i, y); page.Controls.Add(scale[i]);
        }
        Note("resolution", y + 2, M + 232);
        y += 26;
        Note("720p is the original and the fastest.", y);
        y += 30;
        fullscreen.Text = "Fullscreen"; Place(fullscreen, M, y, w1); y += 27;
        vsync.Text = "VSync"; Place(vsync, M, y, w1); y += 27;
        int y2 = Section("Controls and start", x2, 14, w1);
        keyboard.Text = "Keyboard as controller"; Place(keyboard, x2, y2, w1); y2 += 27;
        launcher.Text = "Game launcher at startup (Shift shows it)"; Place(launcher, x2, y2, w1); y2 += 40;
        gameLauncher.Text = "Open the game launcher"; Link(gameLauncher, x2, y2); y2 += 26;
        gameLauncher.LinkClicked += delegate { Launch("--launcher"); };
        shortcut.Text = "Desktop shortcut"; Link(shortcut, x2, y2);
        shortcut.LinkClicked += delegate { MakeShortcut(); };
        y = Section("Camera", M, Math.Max(y, y2 + 26) + 13, CW);
        DarkCombo(fov, new object[0]); Place(fov, M, y, 130);
        Note("field of view; higher shows more around the character", y + 3, M + 140); y += 34;
        DarkCombo(camSpeed, new object[0]); Place(camSpeed, M, y, 130);
        Note("camera speed: how fast the right stick turns the camera", y + 3, M + 140); y += 38;
        wideCam.Text = "Wider camera range"; Place(wideCam, M, y, 240);
        Note("goes higher, and lower with a closer look up", y + 4, M + 250);

        // ---- Setup ----
        NewPage("Setup");
        y = Section("Folder", M, 14, CW);
        Place(rootBox, M, y, CW - 102); rootBox.Text = root; rootBox.ReadOnly = inRepo;
        Place(browseRoot, M + CW - 94, y - 1, 94); browseRoot.Text = "Browse..."; Style(browseRoot, false);
        browseRoot.Click += delegate { PickFolder(); };
        rootBox.Leave += delegate { SetRoot(rootBox.Text); };
        y += 28;
        Note(inRepo ? "Running from the source folder: the game files and tools go next to it."
                    : "The source, the build tools and the game files go here (about 22 GB).", y);
        y += 30;
        y = Section("Build tools", M, y, CW);
        Place(installTools, M, y, 130); installTools.Text = "Install tools"; Style(installTools, false);
        installTools.Click += delegate { Start(InstallTools); };
        tools.AutoSize = false; tools.Location = new Point(M + 140, y + 4); tools.Size = new Size(CW - 140, 22); page.Controls.Add(tools);
        y += 40;
        y = Section("Game", M, y, CW);
        Place(isoBox, M, y, CW - 102);
        var browseIso = new FlatButton(); Place(browseIso, M + CW - 94, y - 1, 94); browseIso.Text = "Browse..."; Style(browseIso, false);
        browseIso.Click += delegate { PickIso(); };
        y += 32;
        y = Status(game, y);
        y = Status(source, y);
        y = Status(sdk, y);
        y = Status(build, y);

        // ---- Graphics ----
        NewPage("Graphics");
        y = Section("Graphics", M, 14, CW);
        DarkCombo(filter, new object[] { "Game default", "Off", "1x", "2x", "4x", "8x", "16x" });
        Place(filter, M, y, 130);
        Note("texture filtering (sharper textures at an angle)", y + 3, M + 140);
        y += 34;
        DarkCombo(upscale, new object[] { "Bilinear", "AMD FSR 1", "AMD CAS" });
        Place(upscale, M, y, 130);
        Note("upscaling to your screen: FSR 1 keeps edges sharp, so 720p looks close to native", y + 3, M + 140);
        y += 34;
        var steps = new object[11];
        for (int i = 0; i <= 10; i++) steps[i] = (i * 10) + "%";
        DarkCombo(sharp, steps);
        Place(sharp, M, y, 130);
        Note("sharpness of FSR 1 (AMD's default is 90%) or CAS", y + 3, M + 140);
        upscale.SelectedIndexChanged += (s, e) =>
        {
            sharp.Enabled = upscale.SelectedIndex > 0;
            sharp.SelectedIndex = (upscale.SelectedIndex == 2 ? casSharp : fsrSharp) / 10;
        };
        sharp.SelectedIndexChanged += (s, e) =>
        {
            if (upscale.SelectedIndex == 1) fsrSharp = sharp.SelectedIndex * 10;
            else if (upscale.SelectedIndex == 2) casSharp = sharp.SelectedIndex * 10;
        };
        y += 34;
        DarkCombo(aa, new object[] { "Off", "FXAA", "FXAA extreme" });
        Place(aa, M, y, 130);
        Note("anti-aliasing: smooths jagged edges before upscaling", y + 3, M + 140);
        y += 38;
        mips.Text = "Generate missing mipmaps"; Place(mips, M, y, 240);
        Note("less shimmer on distant textures", y + 4, M + 250); y += 30;
        dof.Text = "Depth of field"; Place(dof, M, y, 240);
        Note("the game's distance blur; off gives a sharp picture", y + 4, M + 250); y += 30;
        spacing.Text = "Proportional text spacing"; Place(spacing, M, y, 240);
        Note("off keeps the console's even letter spacing", y + 4, M + 250); y += 30;

        // ---- DLC ----
        NewPage("DLC");
        y = Section("Downloadable content", M, 14, CW);
        Place(dlcBox, M, y, CW - 102);
        var browseDlc = new FlatButton(); Place(browseDlc, M + CW - 94, y - 1, 94); browseDlc.Text = "Browse..."; Style(browseDlc, false);
        browseDlc.Click += delegate { PickDlc(); };
        dlcBox.Leave += delegate { ScanDlc(); };
        y += 32;
        dlcList.BackColor = Card; dlcList.ForeColor = Fg; dlcList.BorderStyle = BorderStyle.None;
        dlcList.IntegralHeight = false; dlcList.SelectionMode = SelectionMode.None;
        Place(dlcList, M, y, CW); dlcList.Height = PageH - y - 52;
        Place(installDlc, M, PageH - 40, 130); installDlc.Text = "Install DLC"; Style(installDlc, false);
        installDlc.Click += delegate { Start(InstallDlc); };

        // ---- Log ----
        logPage = NewPage("Log");
        log.Multiline = true; log.ReadOnly = true; log.ScrollBars = ScrollBars.Vertical; log.WordWrap = true;
        log.BackColor = Color.FromArgb(16, 13, 18); log.ForeColor = Color.FromArgb(200, 194, 206);
        log.BorderStyle = BorderStyle.None; log.Font = new Font("Consolas", 8.5f);
        Place(log, M, 14, CW); log.Height = PageH - 28;

        // ---- bottom bar ----
        statusLine.AutoSize = false; statusLine.AutoEllipsis = true; statusLine.ForeColor = Dim;
        statusLine.SetBounds(M, 22, PageW - M - 330, 22); bar.Controls.Add(statusLine);
        runSetup.Text = "Set up and build"; Style(runSetup, false); runSetup.SetBounds(PageW - M - 300, 14, 170, 36); bar.Controls.Add(runSetup);
        runSetup.Click += delegate { Start(() => SetUp()); };
        play.Text = "PLAY"; Style(play, true); play.Font = new Font("Segoe UI Semibold", 11f);
        play.SetBounds(PageW - M - 120, 14, 120, 36); bar.Controls.Add(play);
        play.Click += delegate { Play(); };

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
        bool ready = File.Exists(GameExe) && GameReady();
        statusLine.Text = ready ? "Ready: press PLAY." : "Not set up yet: see Setup.";
        ShowPage(pages[ready ? 0 : 1]);
        if (cli == null && !Launcher) CheckUpdates();
        FormClosing += (s, e) =>
        {
            if (busy && MessageBox.Show(this, "A step is still running. Quit anyway?", Text, MessageBoxButtons.YesNo,
                                        MessageBoxIcon.Warning) != DialogResult.Yes) e.Cancel = true;
        };
    }

    // ---- update check: a newer setup release, or new source commits (Set up and build gets them) ----
    readonly LinkLabel update = new LinkLabel();
    void CheckUpdates()
    {
        update.AutoSize = false; update.SetBounds(16, H - 84, Side - 24, 44); update.Visible = false;
        update.LinkColor = Accent; update.ActiveLinkColor = Fg; update.BackColor = SideBg;
        sidebar.Controls.Add(update);
        var t = new Thread(() =>
        {
            try
            {
                ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
                string release = GitHub("releases/latest");
                var tag = Regex.Match(release, "\"tag_name\"\\s*:\\s*\"setup-v([0-9.]+)\"");
                var page = Regex.Match(release, "\"html_url\"\\s*:\\s*\"(https://github.com/[^\"]+/releases/tag/[^\"]+)\"");
                if (tag.Success && page.Success && Number(tag.Groups[1].Value) > Number(Version))
                {
                    string url = page.Groups[1].Value, text = "Setup " + tag.Groups[1].Value + " is out: download it";
                    BeginInvoke(new Action(() => ShowUpdate(text, url)));
                    return;
                }
                string local = inRepo ? null : LocalHead();
                if (local == null) return;
                var remote = Regex.Match(GitHub("commits/main"), "\"sha\"\\s*:\\s*\"([0-9a-f]{40})\"");
                if (remote.Success && remote.Groups[1].Value != local)
                    BeginInvoke(new Action(() => ShowUpdate("Game update available: press Set up and build", null)));
            }
            catch { }  // offline or rate limited: no notice
        });
        t.IsBackground = true;
        t.Start();
    }
    // Versions are decimal numbers: 1.6 < 1.61 < 1.7.
    static decimal Number(string version)
    {
        return decimal.Parse(version, System.Globalization.CultureInfo.InvariantCulture);
    }
    static string GitHub(string path)
    {
        using (var w = new WebClient())
        {
            w.Headers[HttpRequestHeader.UserAgent] = "OneeVorteX-setup";
            w.Headers[HttpRequestHeader.Accept] = "application/vnd.github+json";
            return w.DownloadString("https://api.github.com/repos/d4rksp4rt4n/OneeVorteX/" + path);
        }
    }
    // The source's checked-out commit, read from .git (no Git needed).
    string LocalHead()
    {
        try
        {
            string git = Path.Combine(repo, ".git"), head = File.ReadAllText(Path.Combine(git, "HEAD")).Trim();
            if (!head.StartsWith("ref: ")) return head;
            string name = head.Substring(5), loose = Path.Combine(git, name.Replace('/', '\\'));
            if (File.Exists(loose)) return File.ReadAllText(loose).Trim();
            var packed = File.ReadAllLines(Path.Combine(git, "packed-refs")).FirstOrDefault(l => l.EndsWith(" " + name));
            return packed == null ? null : packed.Split(' ')[0];
        }
        catch { return null; }
    }
    void ShowUpdate(string text, string url)
    {
        update.Text = text; update.Visible = true;
        update.LinkClicked += delegate
        {
            if (url != null) { try { Process.Start(url); } catch { } }
            else ShowPage(pages[1]);
        };
        if (!busy) statusLine.Text = text + ".";
    }

    public static readonly Color SideBg = Color.FromArgb(17, 14, 20), Line = Color.FromArgb(60, 50, 64);

    // ---- layout helpers (they add to the page being built) ----
    Panel NewPage(string name)
    {
        page = new Panel { Visible = false, BackColor = Bg };
        page.SetBounds(Side, HeaderH, PageW, PageH);
        page.Tag = name;
        Controls.Add(page); pages.Add(page);
        var p = page;
        var n = new NavButton { Text = name };
        n.SetBounds(0, 124 + 42 * nav.Count, Side, 40);
        n.Click += delegate { ShowPage(p); };
        sidebar.Controls.Add(n); nav.Add(n);
        return page;
    }
    void ShowPage(Panel p)
    {
        foreach (var q in pages) q.Visible = q == p;
        for (int i = 0; i < nav.Count; i++) nav[i].Selected = pages[i] == p;
        pageTitle = (string)p.Tag;
        header.Invalidate();
    }
    void Place(Control c, int x, int y, int w)
    {
        c.Location = new Point(x, y); c.Width = w;
        var t = c as TextBox;
        if (t != null && !t.Multiline) { t.BackColor = Card; t.ForeColor = Fg; t.BorderStyle = BorderStyle.FixedSingle; }
        if (c is Toggle) c.ForeColor = Fg;
        page.Controls.Add(c);
    }
    static void DarkCombo(ComboBox c, object[] items)
    {
        c.DropDownStyle = ComboBoxStyle.DropDownList; c.FlatStyle = FlatStyle.Flat;
        c.BackColor = Card; c.ForeColor = Fg;
        c.DrawMode = DrawMode.OwnerDrawFixed;  // the system draws a white box otherwise
        c.DrawItem += (s, e) =>
        {
            if (e.Index < 0) return;
            bool hot = (e.State & DrawItemState.Selected) != 0 && (e.State & DrawItemState.ComboBoxEdit) == 0;
            using (var b = new SolidBrush(hot ? Color.FromArgb(52, 46, 58) : Card)) e.Graphics.FillRectangle(b, e.Bounds);
            TextRenderer.DrawText(e.Graphics, c.Items[e.Index].ToString(), c.Font, e.Bounds, Fg,
                                  TextFormatFlags.VerticalCenter | TextFormatFlags.Left);
        };
        c.Items.AddRange(items);
    }
    void Link(LinkLabel l, int x, int y)
    {
        l.AutoSize = true; l.LinkColor = Fg; l.ActiveLinkColor = Accent; l.DisabledLinkColor = Dim; l.Location = new Point(x, y);
        page.Controls.Add(l);
    }
    int Section(string name, int x, int y, int w)
    {
        page.Controls.Add(new Label { Text = name.ToUpperInvariant(), Font = new Font("Segoe UI Semibold", 9f), ForeColor = Accent,
                                      AutoSize = true, Location = new Point(x, y) });
        page.Controls.Add(new Label { BackColor = Line, Location = new Point(x, y + 20), Size = new Size(w, 1) });
        return y + 28;
    }
    static Image LoadImage(string name)
    {
        try { using (var st = typeof(Setup).Assembly.GetManifestResourceStream(name)) return st == null ? null : Image.FromStream(st); }
        catch { return null; }
    }
    // The banner (cropped to the header) fading into the page, the logo on its right, the page's name.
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
        var fade = new Rectangle(r.X, r.Bottom - 70, r.Width, 71);
        using (var b = new System.Drawing.Drawing2D.LinearGradientBrush(fade, Color.FromArgb(0, Bg), Bg, 90f)) g.FillRectangle(b, fade);
        if (Logo != null)
        {
            int h = r.Height + 30, w = h * Logo.Width / Logo.Height;
            g.DrawImage(Logo, new Rectangle(r.Right - w - 40, r.Y - 18, w, h));
        }
        using (var f = new Font("Segoe UI Semibold", 20f))
            TextRenderer.DrawText(g, pageTitle, f, new Point(M - 4, r.Bottom - 50), Fg, TextFormatFlags.NoPrefix);
    }
    void PaintSidebar(Graphics g)
    {
        g.TextRenderingHint = System.Drawing.Text.TextRenderingHint.ClearTypeGridFit;
        using (var f = new Font("Segoe UI Semibold", 19f)) TextRenderer.DrawText(g, "OneeVorteX", f, new Point(18, 22), Accent);
        TextRenderer.DrawText(g, "Onechanbara:\nBikini Samurai Squad", Font, new Rectangle(20, 60, Side - 30, 44), Dim, TextFormatFlags.WordBreak);
        using (var p = new Pen(Line)) g.DrawLine(p, 18, 112, Side - 18, 112);
        TextRenderer.DrawText(g, "Setup " + Version, Font, new Point(20, H - 34), Dim);
    }
    int Status(Label l, int y)
    {
        l.AutoSize = false; l.AutoEllipsis = true; l.Location = new Point(M, y); l.Size = new Size(CW, 22); l.ForeColor = Dim;
        page.Controls.Add(l);
        return y + 24;
    }
    void Note(string text, int y, int x = M)
    {
        page.Controls.Add(new Label { Text = text, ForeColor = Dim, AutoSize = true, Location = new Point(x, y) });
    }
    static void Style(Button b, bool primary)
    {
        var fb = b as FlatButton;
        if (fb != null) fb.Primary = primary;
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
    // The toolchain's Git, or one that is installed.
    string Git()
    {
        string own = Path.Combine(Toolchain, @"git\cmd\git.exe");
        if (File.Exists(own)) return own;
        string pf = Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles);
        return FindOnPath("git.exe", Path.Combine(pf, @"Git\cmd"));
    }
    // get-toolchain.ps1 marks each part it finished.
    bool ToolchainReady()
    {
        return new[] { "llvm", "xwin", "cmake", "ninja", "git", "python", "msvc" }.All(d => File.Exists(Path.Combine(Toolchain, d, ".done")));
    }
    // The game needs the Visual C++ runtime at least as new as the one it's built with.
    static bool RuntimeReady()
    {
        try
        {
            string dll = Path.Combine(Environment.SystemDirectory, "msvcp140_atomic_wait.dll");
            if (!File.Exists(dll)) return false;
            var v = FileVersionInfo.GetVersionInfo(dll);
            return v.FileMajorPart > 14 || v.FileMajorPart == 14 && v.FileMinorPart >= 52;
        }
        catch { return false; }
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
        bool tc = ToolchainReady(), rt = RuntimeReady(), tools_ok = tc && rt;
        Mark(tools, tools_ok, tools_ok ? "Build tools ready (" + Toolchain + ")"
             : "Missing: " + string.Join(", ", new[] { tc ? null : "build tools (about 1.6 GB, no administrator rights)", rt ? null : "Visual C++ runtime" }.Where(s => s != null)));
        bool game_ok = GameReady();
        Mark(game, game_ok, game_ok ? "Game files ready (" + root + @"\default.xex, Media)"
             : "Game files: choose your disc image above; it is checked and extracted when you set up");
        bool src = File.Exists(Path.Combine(repo, "onechanbara_manifest.toml"));
        Mark(source, src, src ? "Source: " + repo : "Source: downloaded when you set up");
        bool sdk_ok = File.Exists(Sdk);
        Mark(sdk, sdk_ok, sdk_ok ? "ReXGlue SDK built" : "ReXGlue SDK: built when you set up (first time, about 10 minutes)");
        bool built = File.Exists(GameExe);
        Mark(build, built, built ? "Game built: " + GameExe : "Game: built when you set up (first time, 10 to 30 minutes)");
        installTools.Enabled = !busy && !tools_ok;
        runSetup.Enabled = !busy;
        play.Enabled = gameLauncher.Enabled = shortcut.Enabled = !busy && built && game_ok;
        browseRoot.Enabled = !busy && !inRepo;
        installDlc.Enabled = !busy && built && File.Exists(Sdk) && packages.Any(k => k.State == DlcState.New);
    }

    // Scaled for the screen's DPI, the window can be taller than a small screen: then it scrolls.
    protected override void OnLoad(EventArgs e)
    {
        base.OnLoad(e);
        var area = Screen.FromControl(this).WorkingArea;
        if (Height <= area.Height) return;
        AutoScroll = true; Width += SystemInformation.VerticalScrollBarWidth; Height = area.Height;
        Location = new Point(Math.Max(area.Left, area.Left + (area.Width - Width) / 2), area.Top);
    }

    // ---- running things ----
    StreamWriter logFile;
    void Log(string line)
    {
        if (line == null) return;
        if (cli != null)
        {
            cli.WriteLine(line);
            lock (cli) try
            {
                if (logFile == null)
                    logFile = new StreamWriter(Path.Combine(Application.StartupPath, "setup.log"), true) { AutoFlush = true };
                logFile.WriteLine(DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss ") + line);
            }
            catch { }
            return;
        }
        if (InvokeRequired) { BeginInvoke(new Action<string>(Log), line); return; }
        if (log.TextLength > 400000) log.Text = log.Text.Substring(200000);
        log.AppendText(line + Environment.NewLine);
        if (line.Trim().Length > 0) statusLine.Text = line.Trim();
        // setup.log next to the setup, for reports.
        try
        {
            if (logFile == null)
                logFile = new StreamWriter(Path.Combine(Application.StartupPath, "setup.log"), true) { AutoFlush = true };
            logFile.WriteLine(DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss ") + line);
        }
        catch { }
    }

    void Start(Func<bool> job)
    {
        if (busy) return;
        busy = true; Refresh2();
        ShowPage(logPage);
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
        if (!ToolchainReady())
        {
            bool accepted = acceptMs;
            if (cli == null) Invoke(new Action(() => accepted = MessageBox.Show(this,
                "The build tools include Microsoft's C++ runtime libraries and Windows SDK, which are downloaded from Microsoft " +
                "and come under its license:\n\n" + MsLicense + "\n\nDo you accept it?", "Microsoft license",
                MessageBoxButtons.YesNo, MessageBoxIcon.Question) == DialogResult.Yes));
            if (!accepted) { Log("The build tools need Microsoft's license accepted (" + MsLicense + ")."); return false; }
            // The script that fetches the toolchain is built into the setup; from <root>\tools it fills <root>\tools\toolchain.
            string script = Path.Combine(root, @"tools\get-toolchain.ps1");
            Directory.CreateDirectory(Path.GetDirectoryName(script));
            using (var st = typeof(Setup).Assembly.GetManifestResourceStream("get-toolchain.ps1"))
            using (var f = File.Create(script)) st.CopyTo(f);
            Log("Downloading the build tools (about 1.6 GB)...");
            Progress(0.05, "Downloading the build tools (about 1.6 GB)");
            if (Run("powershell.exe", "-NoProfile -ExecutionPolicy Bypass -File \"" + script + "\" -AcceptMicrosoftLicense", root) != 0 || !ToolchainReady())
                return false;
        }
        if (!RuntimeReady() && cli != null)
        {
            // Its installer needs administrator rights, which a setup step must not ask for.
            Log("The game needs the latest Microsoft Visual C++ runtime: install it from https://aka.ms/vc14/vc_redist.x64.exe, then set up again.");
            return false;
        }
        if (!RuntimeReady())
        {
            Log("Installing the Visual C++ runtime...");
            string redist = Path.Combine(Path.GetTempPath(), "vc_redist.x64.exe");
            try
            {
                ServicePointManager.SecurityProtocol = SecurityProtocolType.Tls12;
                using (var w = new WebClient()) w.DownloadFile("https://aka.ms/vc14/vc_redist.x64.exe", redist);
            }
            catch (Exception e) { Log("Couldn't download it: " + e.Message); return false; }
            int code = RunElevated(redist, "/install /passive /norestart");
            if (code != 0 && code != 3010 && code != 1638) { Log("The Visual C++ runtime installer stopped (" + code + ")."); return false; }
        }
        Log("Build tools are ready.");
        return true;
    }

    bool SetUp(string disc = null)
    {
        if (!ToolchainReady() || !RuntimeReady()) { Log("Install the build tools first (Install tools)."); return false; }
        Directory.CreateDirectory(root);
        var drive = new DriveInfo(Path.GetPathRoot(root));
        if (!File.Exists(GameExe) && drive.AvailableFreeSpace < NeededBytes)
            Log("Warning: " + drive.Name + " has " + (drive.AvailableFreeSpace >> 30) + " GB free; the setup needs about 20 GB.");

        // Source: without the window, the release's own tag, so the build matches the release.
        Progress(0.30, "Getting the OneeVorteX source");
        string tag = "setup-v" + Version;
        if (!File.Exists(Path.Combine(repo, "onechanbara_manifest.toml")))
        {
            if (Directory.Exists(repo) && Directory.EnumerateFileSystemEntries(repo).Any())
            { Log(repo + " exists but isn't the OneeVorteX source. Move it away or pick another folder."); return false; }
            Log("Downloading the OneeVorteX source...");
            if (Run(Git(), "clone " + (cli != null ? "--branch " + tag + " " : "") + RepoUrl + " \"" + repo + "\"", root) != 0) return false;
        }
        else if (cli != null && !inRepo)
        {
            Log("Updating the source to " + tag + "...");
            if (Run(Git(), "-C \"" + repo + "\" fetch --tags --force origin", root) != 0 ||
                Run(Git(), "-C \"" + repo + "\" checkout --force " + tag, root) != 0) return false;
        }
        else if (!inRepo)
        {
            Log("Updating the source...");
            if (Run(Git(), "-C \"" + repo + "\" pull --ff-only", root) != 0) Log("Couldn't update the source; building the one there.");
        }

        // SDK: every time, so an updated source's new patches get in (nothing to do takes seconds).
        {
            Progress(0.35, File.Exists(Sdk) ? "Updating the ReXGlue SDK" : "Building the ReXGlue SDK (first time, about 10 minutes)");
            DropMovedCache(Path.Combine(root, @"tools\rexglue-src"));
            Log(File.Exists(Sdk) ? "Updating the ReXGlue SDK..." : "Building the ReXGlue SDK...");
            if (RunScript("build-sdk.ps1", "") != 0 || !File.Exists(Sdk)) return false;
        }

        // Game files
        Progress(0.55, "Checking your game files");
        if (!GameReady() && !ExtractGame(disc)) return false;

        // Game
        Progress(0.62, "Building the game (first time, 10 to 30 minutes)");
        DropMovedCache(repo);
        Log("Building the game...");
        if (RunScript("build.ps1", "relwithdebinfo") != 0 || !File.Exists(GameExe)) return false;

        string error = null;
        Ui(() => error = SaveOptions());
        if (error != null) { Log(error); return false; }
        Ui(ScanDlc);
        Log("Ready: press Play.");
        return true;
    }

    // A disc image is extracted; a folder with default.xex and Media (an extracted disc) is copied.
    bool ExtractGame(string iso)
    {
        if (cli == null) Invoke(new Action(() => iso = isoBox.Text.Trim()));
        if (!string.IsNullOrEmpty(iso) && Directory.Exists(iso))
        {
            string x = Path.Combine(iso, "default.xex");
            if (!File.Exists(x) || !Directory.Exists(Path.Combine(iso, "Media"))) return WrongGame("That folder has no default.xex and Media: is it the extracted game disc?");
            if (!XexSupported(x)) return WrongGame("This isn't the supported release (Onechanbara: Bikini Samurai Squad, Xbox 360, title 445007EA).");
            Log("Copying the game files...");
            File.Copy(x, Xex, true);
            CopyTree(Path.Combine(iso, "Media"), Media);
            return true;
        }
        if (string.IsNullOrEmpty(iso) || !File.Exists(iso)) return WrongGame("Choose your disc image (.iso) under Game.");
        string temp = Path.Combine(root, "_disc");
        if (Directory.Exists(temp)) Directory.Delete(temp, true);
        Log("Extracting the disc image...");
        if (Run(Sdk, "vfs dump \"" + iso + "\" \"" + temp + "\"", root) != 0) return false;
        string xex = Path.Combine(temp, "default.xex");
        if (!File.Exists(xex) || !Directory.Exists(Path.Combine(temp, "Media")))
        { Directory.Delete(temp, true); return WrongGame("That image has no default.xex and Media: is it the game disc?"); }
        if (!XexSupported(xex))
        { Directory.Delete(temp, true); return WrongGame("This disc isn't the supported release (Onechanbara: Bikini Samurai Squad, Xbox 360, title 445007EA)."); }
        File.Copy(xex, Xex, true);
        MoveTree(Path.Combine(temp, "Media"), Media);
        Directory.Delete(temp, true);
        Log("Game files are in " + root + ".");
        return true;
    }
    bool WrongGame(string reason)
    {
        Log(reason);
        if (cli != null) cli.WriteLine("wrong-input game " + reason);
        return false;
    }
    static void CopyTree(string from, string to)
    {
        Directory.CreateDirectory(to);
        foreach (var f in Directory.GetFiles(from)) File.Copy(f, Path.Combine(to, Path.GetFileName(f)), true);
        foreach (var d in Directory.GetDirectories(from)) CopyTree(d, Path.Combine(to, Path.GetFileName(d)));
    }
    // A CMake build folder remembers its source's path: after the whole folder moved, start it over.
    static void DropMovedCache(string src)
    {
        string build = Path.Combine(src, @"out\build\win-amd64"), cache = Path.Combine(build, "CMakeCache.txt");
        try
        {
            var home = File.Exists(cache) ? File.ReadLines(cache).FirstOrDefault(l => l.StartsWith("CMAKE_HOME_DIRECTORY:INTERNAL=")) : null;
            if (home == null) return;
            string was = Path.GetFullPath(home.Substring(home.IndexOf('=') + 1)).TrimEnd('\\');
            if (string.Equals(was, Path.GetFullPath(src).TrimEnd('\\'), StringComparison.OrdinalIgnoreCase)) return;
            File.Delete(cache);
            if (Directory.Exists(Path.Combine(build, "CMakeFiles"))) Directory.Delete(Path.Combine(build, "CMakeFiles"), true);
        }
        catch { }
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
        MarkDlc();
        if (packages.Count == 0)
            dlcList.Items.Add(dir.Length == 0 ? "Choose the folder with your DLC packages." : "No DLC packages of this game there.");
        else if (!File.Exists(GameExe))
            dlcList.Items.Add("They can be installed once the game is built.");
        Refresh2();
    }
    void MarkDlc()
    {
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
                Ui(ScanDlc);
                return false;
            }
        }
        Ui(ScanDlc);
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
        string fx = Get(lines, "gpu.xenos", "present_effect");
        int v;
        if (int.TryParse(Get(lines, "gpu.xenos", "present_fsr_sharpness_reduction"), out v))
            fsrSharp = (100 - Math.Min(200, Math.Max(0, v)) / 2 + 5) / 10 * 10;
        if (int.TryParse(Get(lines, "gpu.xenos", "present_cas_sharpness"), out v))
            casSharp = (Math.Min(100, Math.Max(0, v)) + 5) / 10 * 10;
        upscale.SelectedIndex = -1;  // so the sharpness combo always follows the next line
        upscale.SelectedIndex = fx == "fsr" ? 1 : fx == "cas" ? 2 : 0;
        string fxaa = Get(lines, "gpu.xenos", "swap_post_effect");
        aa.SelectedIndex = fxaa == "fxaa" ? 1 : fxaa == "fxaa_extreme" ? 2 : 0;
        vsync.Checked = Get(lines, "gpu", "vsync") != "false";
        fullscreen.Checked = Get(lines, "ui", "fullscreen") != "false";
        spacing.Checked = Get(lines, "onechanbara", "proportional_text") != "false";
        keyboard.Checked = Get(lines, "hid", "mnk_mode") == "true";
        dof.Checked = Get(lines, "onechanbara", "depth_of_field") != "false";
        launcher.Checked = Get(lines, "onechanbara", "show_launcher") != "false";
        LoadPercent(fov, Get(lines, "onechanbara", "fov_scale"), 150);
        LoadPercent(camSpeed, Get(lines, "onechanbara", "camera_speed"), 200);
        wideCam.Checked = Get(lines, "onechanbara", "wide_camera_range") == "true";
    }
    // Fills a combo with 50% to max% in tens, plus the current value when the game's slider set one between.
    static void LoadPercent(ComboBox c, string value, int max)
    {
        int v;
        if (!int.TryParse(value, out v)) v = 100;
        v = Math.Max(50, Math.Min(max, v));
        c.Items.Clear();
        foreach (int i in Enumerable.Range(5, max / 10 - 4).Select(i => i * 10).Union(new[] { v }).OrderBy(i => i)) c.Items.Add(i + "%");
        c.SelectedItem = v + "%";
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
            Set(lines, "gpu.xenos", "present_effect", "'" + new[] { "bilinear", "fsr", "cas" }[Math.Max(0, upscale.SelectedIndex)] + "'");
            Set(lines, "gpu.xenos", "present_fsr_sharpness_reduction", ((100 - fsrSharp) * 2).ToString());
            Set(lines, "gpu.xenos", "present_cas_sharpness", casSharp.ToString());
            Set(lines, "gpu.xenos", "swap_post_effect", "'" + new[] { "none", "fxaa", "fxaa_extreme" }[Math.Max(0, aa.SelectedIndex)] + "'");
            Set(lines, "ui", "fullscreen", fullscreen.Checked ? "true" : "false");
            Set(lines, "onechanbara", "proportional_text", spacing.Checked ? "true" : "false");
            Set(lines, "hid", "mnk_mode", keyboard.Checked ? "true" : "false");
            Set(lines, "onechanbara", "depth_of_field", dof.Checked ? "true" : "false");
            Set(lines, "onechanbara", "show_launcher", launcher.Checked ? "true" : "false");
            Set(lines, "onechanbara", "fov_scale", fov.Text.TrimEnd('%'));
            Set(lines, "onechanbara", "camera_speed", camSpeed.Text.TrimEnd('%'));
            Set(lines, "onechanbara", "wide_camera_range", wideCam.Checked ? "true" : "false");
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
    // OneeVorteX.lnk on the desktop: the game with its launcher, with the game's icon.
    void MakeShortcut()
    {
        string error = SaveOptions();
        if (error != null) { Log(error); return; }
        try
        {
            string lnk = Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.DesktopDirectory), "OneeVorteX.lnk");
            object shell = Activator.CreateInstance(Type.GetTypeFromProgID("WScript.Shell"));
            object link = shell.GetType().InvokeMember("CreateShortcut", System.Reflection.BindingFlags.InvokeMethod, null, shell, new object[] { lnk });
            Action<string, object> set = (name, value) =>
                link.GetType().InvokeMember(name, System.Reflection.BindingFlags.SetProperty, null, link, new[] { value });
            set("TargetPath", GameExe);
            set("WorkingDirectory", Path.GetDirectoryName(GameExe));
            set("IconLocation", GameExe + ",0");
            set("Description", "Onechanbara: Bikini Samurai Squad (OneeVorteX)");
            link.GetType().InvokeMember("Save", System.Reflection.BindingFlags.InvokeMethod, null, link, null);
            Log("Shortcut created: " + lnk);
        }
        catch (Exception e) { Log("Couldn't create the shortcut: " + e.Message); }
    }
    void Launch(string args)
    {
        try { Process.Start(new ProcessStartInfo(GameExe, args) { WorkingDirectory = Path.GetDirectoryName(GameExe) }); }
        catch (Exception e) { Log("Couldn't start the game: " + e.Message); }
    }
}
