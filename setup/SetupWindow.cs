// The setup's window: WPF on the .NET Framework that ships with Windows, laid out in SetupWindow.xaml.
// Home shows one of three things (first run, the build's steps, ready to play) above a bar with the
// one main button; Settings, Controls (SetupControls.cs), DLC and Log are the other tabs. What it does
// is in OneeVorteXSetup.cs.
using System;
using System.Collections.Concurrent;
using System.Collections.Generic;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Threading;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Controls.Primitives;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Media;
using System.Windows.Media.Animation;
using System.Windows.Media.Imaging;
using System.Windows.Threading;
using Rectangle = System.Windows.Shapes.Rectangle;

partial class SetupWindow
{
    static readonly string[] Tabs = { "Home", "Settings", "Controls", "Dlc", "Log" };
    static readonly string[] StepNames = { "Build tools", "Source", "ReXGlue SDK", "Game files", "Game" };
    static readonly string[] StepTimes = { "1.6 GB download", "from GitHub", "about 10 min", "from your disc", "10 to 30 min" };

    readonly Setup setup;
    Window w;
    bool busy, building, failed, changingFolder;
    volatile int step;
    DateTime started;
    string lastLine = "", updateUrl;
    readonly ConcurrentQueue<string> lines = new ConcurrentQueue<string>();  // log lines not shown yet
    readonly DispatcherTimer timer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(200) };

    T Get<T>(string name) where T : class { return (T)w.FindName(name); }
    TextBlock Text(string name) { return Get<TextBlock>(name); }
    TextBox Box(string name) { return Get<TextBox>(name); }
    Button Btn(string name) { return Get<Button>(name); }
    bool On(string name) { return Get<ToggleButton>(name).IsChecked == true; }
    void Turn(string name, bool on) { Get<ToggleButton>(name).IsChecked = on; }
    void Visible(string name, bool visible) { Get<UIElement>(name).Visibility = visible ? Visibility.Visible : Visibility.Collapsed; }

    public static void Run(Setup setup)
    {
        var app = new Application();
        app.DispatcherUnhandledException += (s, e) =>
        {
            setup.Log("Error: " + e.Exception.Message);
            MessageBox.Show(e.Exception.Message, "OneeVorteX setup", MessageBoxButton.OK, MessageBoxImage.Error);
            e.Handled = true;
        };
        app.Run(new SetupWindow(setup).w);
    }

    SetupWindow(Setup setup)
    {
        this.setup = setup;
        using (var s = Resource("SetupWindow.xaml")) w = (Window)System.Windows.Markup.XamlReader.Load(s);
        w.Title = "OneeVorteX setup " + Setup.Version;
        Text("VersionText").Text = "Setup " + Setup.Version;
        Get<Rectangle>("Art").Fill = new ImageBrush(Picture("banner.jpg")) { Stretch = Stretch.UniformToFill, AlignmentY = AlignmentY.Top };
        Get<Image>("Logo").Source = Picture("logo.png");
        Frame();
        WireEngine();
        WireHome();
        WireSettings();
        WireControls();
        WireDlc();
        ShowOptions();
        timer.Tick += delegate { Flush(); };
        timer.Start();

        try
        {
            string guess = Directory.GetDirectories(setup.Root).FirstOrDefault(
                d => Path.GetFileName(d).IndexOf("DLC", StringComparison.OrdinalIgnoreCase) >= 0);
            if (guess != null) Box("DlcFolder").Text = guess;
        }
        catch { }
        ScanDlc();
        Refresh();
        Get<RadioButton>("TabHome").IsChecked = true;
        if (!Setup.Launcher) setup.CheckUpdates((text, url) => w.Dispatcher.BeginInvoke(new Action(() => ShowUpdate(text, url))));
    }

    static Stream Resource(string name) { return typeof(SetupWindow).Assembly.GetManifestResourceStream(name); }
    static BitmapImage Picture(string name)
    {
        var b = new BitmapImage();
        using (var s = Resource(name)) { b.BeginInit(); b.CacheOption = BitmapCacheOption.OnLoad; b.StreamSource = s; b.EndInit(); }
        return b;
    }

    // ---- the window itself ----
    void Frame()
    {
        // Own title bar: drag by the banner, our minimize and close buttons.
        Get<Grid>("Hero").MouseLeftButtonDown += (o, e) => { if (e.LeftButton == MouseButtonState.Pressed) w.DragMove(); };
        Btn("Min").Click += delegate { w.WindowState = WindowState.Minimized; };
        Btn("Close").Click += delegate { w.Close(); };
        w.SourceInitialized += delegate { Shadow(); };
        w.Closing += (s, e) =>
        {
            if (busy && MessageBox.Show(w, "A step is still running. Quit anyway?", w.Title, MessageBoxButton.YesNo,
                                        MessageBoxImage.Warning) != MessageBoxResult.Yes) e.Cancel = true;
        };

        // A screen too small for the window at its DPI: scale the whole window down.
        double fit = Math.Min(1, Math.Min(SystemParameters.WorkArea.Width / w.Width, SystemParameters.WorkArea.Height / w.Height));
        if (fit < 1) { ((FrameworkElement)w.Content).LayoutTransform = new ScaleTransform(fit, fit); w.Width *= fit; w.Height *= fit; }

        foreach (var tab in Tabs)
        {
            string name = tab;
            Get<RadioButton>("Tab" + name).Checked += delegate { Show(name); };
        }
        Get<RadioButton>("TabHome").Click += delegate { changingFolder = false; Refresh(); };
    }

    static Duration Ms(int ms)  // none when Windows' animations are off
    {
        return new Duration(TimeSpan.FromMilliseconds(SystemParameters.ClientAreaAnimation ? ms : 0));
    }

    // The banner is tall on Home and shrinks to a strip on the other tabs.
    void Show(string tab)
    {
        StopListening();
        foreach (var n in Tabs) Visible(n == "Log" ? "LogBox" : n, n == tab);
        if (tab == "Log") w.Dispatcher.BeginInvoke(DispatcherPriority.Loaded, new Action(() => Box("LogBox").ScrollToEnd()));
        if (tab != "Home" && changingFolder) { changingFolder = false; Refresh(); }
        var hero = Get<Grid>("Hero");
        double height = tab == "Home" ? 300 : 140;
        Get<Rectangle>("Fade").Height = tab == "Home" ? 96 : 52;
        var ease = new CubicEase { EasingMode = EasingMode.EaseOut };
        if (w.IsLoaded)
        {
            hero.BeginAnimation(FrameworkElement.HeightProperty, new DoubleAnimation(height, Ms(260)) { EasingFunction = ease });
            var pages = Get<Grid>("Pages");
            pages.BeginAnimation(UIElement.OpacityProperty, new DoubleAnimation(0, 1, Ms(220)));
            ((TranslateTransform)pages.RenderTransform).BeginAnimation(TranslateTransform.YProperty, new DoubleAnimation(14, 0, Ms(260)) { EasingFunction = ease });
        }
        else hero.Height = height;
    }
    void Open(string tab) { Get<RadioButton>("Tab" + tab).IsChecked = true; }

    static Brush Brush(string hex) { return (Brush)new BrushConverter().ConvertFromString(hex); }

    // ---- what the setup reports back ----
    void WireEngine()
    {
        setup.Logged = line => lines.Enqueue(line);
        setup.Step = i => step = i;
        setup.OnUi = a => w.Dispatcher.Invoke(a);
        setup.AskLicense = () => (bool)w.Dispatcher.Invoke(new Func<bool>(() => MessageBox.Show(w,
            "The build tools include Microsoft's C++ runtime libraries and Windows SDK, which are downloaded from Microsoft " +
            "and come under its license:\n\n" + Setup.MsLicense + "\n\nDo you accept it?", "Microsoft license",
            MessageBoxButton.YesNo, MessageBoxImage.Question) == MessageBoxResult.Yes));
        setup.Collect = CollectOptions;
        setup.DlcChanged = ShowDlc;
    }

    // Shows the lines logged since the last time, all at once: a build writes thousands.
    void Flush()
    {
        string line;
        var more = new StringBuilder();
        while (lines.TryDequeue(out line))
        {
            more.AppendLine(line);
            if (line.Trim().Length > 0) lastLine = line.Trim();
        }
        if (more.Length > 0)
        {
            var log = Box("LogBox");
            if (log.Text.Length > 400000) log.Text = log.Text.Substring(log.Text.Length - 200000);
            log.AppendText(more.ToString());
            log.ScrollToEnd();
            if (busy) Text("Activity").Text = lastLine;
            if (!busy || !building) Text("Status").Text = lastLine;
        }
        if (busy && building) Steps();
    }

    // ---- Home and the bar ----
    void WireHome()
    {
        var folder = Box("Folder");
        folder.Text = setup.Root;
        folder.IsReadOnly = setup.InRepo;
        folder.LostFocus += delegate { UseFolder(); };
        Btn("BrowseFolder").Click += delegate { PickFolder(folder, "Folder for OneeVorteX"); UseFolder(); };
        Btn("BrowseDisc").Click += delegate
        {
            var d = new Microsoft.Win32.OpenFileDialog { Filter = "Disc image (*.iso)|*.iso|All files (*.*)|*.*", Title = "Your Onechanbara: Bikini Samurai Squad disc image" };
            if (d.ShowDialog(w) == true) Box("Disc").Text = d.FileName;
        };
        Btn("Main").Click += delegate { if (View() == "ready" && !busy) setup.Play(); else Build(); };
        Btn("AltPlay").Click += delegate { setup.Play(); };
        Btn("Rebuild").Click += delegate { Build(); };
        Btn("Launcher").Click += delegate { setup.Launch("--launcher"); };
        Btn("Shortcut").Click += delegate { setup.MakeShortcut(); };
        Btn("Backups").Click += delegate { setup.OpenBackups(); };
        Btn("Mods").Click += delegate { setup.OpenMods(); };
        Btn("Textures").Click += delegate { Start(false, setup.ExportTextures); Open("Log"); };
        Btn("ExportText").Click += delegate { Start(false, setup.ExportText); Open("Log"); };
        Btn("Change").Click += delegate { changingFolder = true; Refresh(); };
        Btn("Retry").Click += delegate { failed = false; changingFolder = true; Refresh(); };
        Btn("ShowLog").Click += delegate { Open("Log"); };
        Btn("Update").Click += delegate
        {
            if (updateUrl != null) { try { Process.Start(updateUrl); } catch { } }
            else { changingFolder = false; Refresh(); Open("Home"); }
        };
    }

    void ShowUpdate(string text, string url)
    {
        updateUrl = url;
        Btn("Update").Content = text;
        Visible("Update", true);
        if (!busy) Text("Status").Text = text + ".";
    }

    void UseFolder()
    {
        if (busy || !setup.SetRoot(Box("Folder").Text)) return;
        Box("Folder").Text = setup.Root;
        failed = false;
        ShowOptions();
        ScanDlc();
        Refresh();
    }

    bool Ready() { return File.Exists(setup.GameExe) && setup.GameReady(); }
    string View()
    {
        return busy && building || failed ? "build" : Ready() && !changingFolder ? "ready" : "new";
    }

    // Shows the state: which Home panel, what the buttons say and which of them work.
    void Refresh()
    {
        string view = View();
        bool ready = Ready();
        Visible("HomeNew", view == "new");
        Visible("HomeBuild", view == "build");
        Visible("HomeReady", view == "ready");

        var main = Btn("Main");
        main.Content = busy ? (building ? "BUILDING…" : "WORKING…") : failed ? "TRY AGAIN" : view == "ready" ? "PLAY" : "SET UP";
        main.IsEnabled = !busy;
        Visible("AltPlay", !busy && ready && view != "ready");
        foreach (var n in new[] { "Rebuild", "Launcher", "Shortcut", "Textures", "ExportText", "Change", "BrowseDlc", "DlcFolder" }) Get<UIElement>(n).IsEnabled = !busy;
        Btn("BrowseFolder").IsEnabled = !busy && !setup.InRepo;
        Visible("Retry", failed);
        Btn("InstallDlc").IsEnabled = !busy && File.Exists(setup.GameExe) && File.Exists(setup.Sdk) && setup.Packages.Any(k => k.State == DlcState.New);

        Animate(busy && building);
        Get<UIElement>("Bar").Visibility = busy && building ? Visibility.Visible : Visibility.Hidden;
        if (view == "new") Checklist();
        if (view == "build") Steps();
        if (!busy)
            Text("Status").Text = failed ? "Stopped: see the log." : view == "ready" ? "Ready: press PLAY."
                                : ready ? "Press SET UP to build again, or PLAY." : "Not set up yet.";
        else if (building) Text("Status").Text = "You can leave this window open and do something else.";
    }

    // First run: what is already there.
    void Checklist()
    {
        var list = Get<WrapPanel>("Have");
        list.Children.Clear();
        bool[] have =
        {
            setup.ToolchainReady() && Setup.RuntimeReady(), File.Exists(Path.Combine(setup.Repo, "onechanbara_manifest.toml")),
            File.Exists(setup.Sdk), setup.GameReady(), File.Exists(setup.GameExe)
        };
        for (int i = 0; i < have.Length; i++)
            list.Children.Add(new TextBlock
            {
                Text = (have[i] ? "\u2714  " : "\u25CB  ") + StepNames[i], Margin = new Thickness(0, 0, 22, 0), FontSize = 12,
                Foreground = Brush(have[i] ? "#6EC878" : "#968E9E")
            });
        // Game files already there: no disc needed.
        Get<UIElement>("Disc").IsEnabled = Get<UIElement>("BrowseDisc").IsEnabled = !have[3];
        Text("DiscNote").Text = have[3] ? "Your game files are already in this folder."
            : "The disc image (.iso) or the extracted disc folder. Microsoft's build tools (1.6 GB) ask you to accept their license.";
    }

    void Steps()
    {
        var steps = Get<UniformGrid>("Steps");
        steps.Children.Clear();
        int at = step;
        for (int i = 0; i < StepNames.Length; i++)
        {
            bool done = i < at, now = i == at, stopped = now && failed;
            var panel = new StackPanel { Margin = new Thickness(0, 0, 10, 0) };
            panel.Children.Add(new Border
            {
                Height = 4, CornerRadius = new CornerRadius(2), Margin = new Thickness(0, 0, 0, 8),
                Background = Brush(done ? "#6EC878" : now ? "#E0303F" : "#3C3240")
            });
            panel.Children.Add(new TextBlock
            {
                Text = (done ? "\u2714  " : stopped ? "\u2716  " : "") + StepNames[i], FontFamily = new FontFamily("Segoe UI Semibold"),
                Foreground = Brush(done || now ? "#EAE4EE" : "#968E9E")
            });
            panel.Children.Add(new TextBlock
            {
                Text = done ? "done" : stopped ? "stopped" : now ? "working…" : StepTimes[i], FontSize = 12,
                Foreground = Brush(stopped ? "#FF5767" : "#968E9E")
            });
            steps.Children.Add(panel);
        }
        Text("BuildHead").Text = failed ? "Setup stopped at “" + StepNames[at] + "”"
                               : "Step " + (at + 1) + " of " + StepNames.Length + ": " + StepNames[at];
        var t = DateTime.Now - started;
        if (busy) Text("Elapsed").Text = "Elapsed " + (t.TotalHours >= 1 ? t.ToString(@"h\:mm\:ss") : t.ToString(@"m\:ss"));
    }

    bool gliding;
    void Animate(bool on)
    {
        if (on == gliding) return;
        gliding = on;
        var glide = (TranslateTransform)Get<Rectangle>("Glide").RenderTransform;
        glide.BeginAnimation(TranslateTransform.XProperty, on && SystemParameters.ClientAreaAnimation
            ? new DoubleAnimation(-220, 940, TimeSpan.FromSeconds(1.6)) { RepeatBehavior = RepeatBehavior.Forever } : null);
    }

    // ---- running things ----
    // SET UP, TRY AGAIN and "Set up and build": the build tools, then everything else.
    void Build()
    {
        if (busy) return;
        UseFolder();
        string disc = Box("Disc").Text.Trim().Trim('"');
        if (!setup.GameReady() && !File.Exists(disc) && !Directory.Exists(disc))
        {
            failed = false; changingFolder = true;
            Refresh(); Open("Home");
            Text("Status").Text = "Choose your disc image or extracted disc folder first.";
            Box("Disc").Focus();
            return;
        }
        changingFolder = false;
        Start(true, () => setup.InstallTools() && setup.SetUp(disc));
        Open("Home");
    }

    void Start(bool isBuild, Func<bool> job)
    {
        if (busy) return;
        busy = true; building = isBuild; failed = false; step = 0; started = DateTime.Now; lastLine = "";
        Text("Activity").Text = "";
        Refresh();
        var t = new Thread(() =>
        {
            bool ok = false;
            try { ok = job(); }
            catch (Exception e) { setup.Log("Error: " + e.Message); }
            w.Dispatcher.BeginInvoke(new Action(() =>
            {
                Flush();
                string why = lastLine;  // before the closing line, which says less
                setup.Log(ok ? "Done." : "Stopped: see the messages above.");
                Flush();
                busy = false;
                bool declined = isBuild && setup.LicenseDeclined;
                failed = isBuild && !ok && !declined;
                Refresh();
                if (failed) Text("Activity").Text = why;
                if (declined || !ok && !isBuild) Text("Status").Text = why;
            }));
        });
        t.IsBackground = true;
        t.Start();
    }

    // ---- settings ----
    void WireSettings()
    {
        Value("Sharp", "SharpText", v => v + "%");
        Value("Fov", "FovText", v => v + "%");
        Value("Speed", "SpeedText", v => v + "%");
        Value("Filter", "FilterText", v => new[] { "Game default", "Off", "1x", "2x", "4x", "8x", "16x" }[v + 1]);
        // Each upscaler keeps its own sharpness; bilinear has none.
        foreach (var n in new[] { "Bilinear", "Fsr", "Cas" }) Get<RadioButton>(n).Checked += delegate
        {
            int up = Upscale();
            var sharp = Get<Slider>("Sharp");
            sharp.IsEnabled = up > 0;
            sharp.Value = up == 2 ? setup.Options.CasSharp : setup.Options.FsrSharp;
        };
        Get<Slider>("Sharp").ValueChanged += (s, e) =>
        {
            if (Upscale() == 1) setup.Options.FsrSharp = (int)Math.Round(e.NewValue);
            else if (Upscale() == 2) setup.Options.CasSharp = (int)Math.Round(e.NewValue);
        };
        Hints(Get<Grid>("Settings"), "Hint");
    }
    int Upscale() { return On("Cas") ? 2 : On("Fsr") ? 1 : 0; }

    void Value(string slider, string label, Func<int, string> show)
    {
        var s = Get<Slider>(slider);
        s.ValueChanged += delegate { Text(label).Text = show((int)Math.Round(s.Value)); };
        Text(label).Text = show((int)Math.Round(s.Value));
    }

    // Each setting's Tag is its explanation: shown under the cards while pointed at or focused.
    void Hints(DependencyObject root, string hint)
    {
        foreach (var child in LogicalTreeHelper.GetChildren(root).OfType<FrameworkElement>())
        {
            var text = child.Tag as string;
            if (text != null)
            {
                child.MouseEnter += delegate { Text(hint).Text = text; };
                child.GotKeyboardFocus += delegate { Text(hint).Text = text; };
                System.Windows.Automation.AutomationProperties.SetHelpText(child, text);
            }
            Hints(child, hint);
        }
    }

    static readonly int[] FrameRates = { 60, 120, 144 };
    void ShowOptions()
    {
        var o = setup.Options;
        Turn(new[] { "Res720", "Res1440", "Res4K" }[o.Scale - 1], true);
        Turn(new[] { "Bilinear", "Fsr", "Cas" }[o.Upscale], true);
        Get<Slider>("Sharp").Value = o.Upscale == 2 ? o.CasSharp : o.FsrSharp;
        Get<Slider>("Sharp").IsEnabled = o.Upscale > 0;
        Turn(new[] { "AaOff", "AaFxaa", "AaExtreme" }[o.Aa], true);
        Get<Slider>("Filter").Value = o.Filter;
        Get<Slider>("Fov").Value = o.Fov;
        Get<Slider>("Speed").Value = o.CameraSpeed;
        foreach (int rate in FrameRates) Turn("Fps" + rate, o.FrameRate == rate);
        ShowMonitors(o.Monitor);
        Turn("Mute", o.MuteBack); Turn("Full", o.Fullscreen); Turn("Vsync", o.Vsync); Turn("Mips", o.Mips); Turn("Fast", o.Fast); Turn("Dof", o.Dof);
        Turn("Spacing", o.Spacing); Turn("Wide", o.WideCamera); Turn("PullIn", o.PullIn); Turn("Keyboard", o.Keyboard); Turn("Coop", o.Coop); Turn("GameLauncher", o.Launcher); Turn("SkipIntro", o.SkipIntro);
        ShowControls();
    }

    // The choice shows with more than one monitor, or when the one chosen before isn't connected: it stays chosen.
    void ShowMonitors(int chosen)
    {
        var sizes = Monitors();
        var row = Get<Panel>("Monitors");
        row.Children.Clear();
        for (int i = 0; i < Math.Max(sizes.Count, chosen); i++)
            row.Children.Add(new RadioButton
            {
                Style = (Style)w.FindResource("Seg"), GroupName = "monitor", IsChecked = i == Math.Max(chosen, 1) - 1,
                Content = i == 0 ? "Main" : (i + 1).ToString(), ToolTip = i < sizes.Count ? sizes[i] : "Not connected"
            });
        Visible("MonitorRow", row.Children.Count > 1);
    }
    // The size of each monitor, in the order the game counts them (SDL's): the main one, then as Windows lists them.
    internal static Func<List<string>> Monitors = delegate
    {
        var main = new List<string>(); var others = new List<string>();
        EnumDisplayMonitors(IntPtr.Zero, IntPtr.Zero, (IntPtr monitor, IntPtr dc, IntPtr area, IntPtr data) =>
        {
            var info = new MonitorInfo { Size = Marshal.SizeOf(typeof(MonitorInfo)) };
            if (GetMonitorInfo(monitor, ref info))
                ((info.Flags & 1) != 0 ? main : others).Add((info.Right - info.Left) + " x " + (info.Bottom - info.Top));
            return true;
        }, IntPtr.Zero);
        return main.Concat(others).ToList();
    };
    delegate bool MonitorFound(IntPtr monitor, IntPtr dc, IntPtr area, IntPtr data);
    [StructLayout(LayoutKind.Sequential)]
    struct MonitorInfo { public int Size, Left, Top, Right, Bottom, WorkLeft, WorkTop, WorkRight, WorkBottom, Flags; }
    [DllImport("user32.dll")] static extern bool EnumDisplayMonitors(IntPtr dc, IntPtr clip, MonitorFound found, IntPtr data);
    [DllImport("user32.dll", EntryPoint = "GetMonitorInfoW")] static extern bool GetMonitorInfo(IntPtr monitor, ref MonitorInfo info);

    void CollectOptions()
    {
        var o = setup.Options;  // the two sharpness values are kept there as they change
        o.Scale = On("Res720") ? 1 : On("Res4K") ? 3 : 2;
        o.Upscale = Upscale();
        o.Aa = On("AaExtreme") ? 2 : On("AaFxaa") ? 1 : 0;
        o.Filter = (int)Math.Round(Get<Slider>("Filter").Value);
        o.Fov = (int)Math.Round(Get<Slider>("Fov").Value);
        o.CameraSpeed = (int)Math.Round(Get<Slider>("Speed").Value);
        foreach (int rate in FrameRates) if (On("Fps" + rate)) o.FrameRate = rate;  // none: another one from the file, kept
        int monitor = Get<Panel>("Monitors").Children.OfType<RadioButton>().ToList().FindIndex(b => b.IsChecked == true) + 1;
        if (monitor > 1 || o.Monitor > 1) o.Monitor = monitor;
        o.MuteBack = On("Mute"); o.Fullscreen = On("Full"); o.Vsync = On("Vsync"); o.Mips = On("Mips"); o.Fast = On("Fast"); o.Dof = On("Dof");
        o.Spacing = On("Spacing"); o.WideCamera = On("Wide"); o.PullIn = On("PullIn"); o.Keyboard = On("Keyboard"); o.Coop = On("Coop"); o.Launcher = On("GameLauncher"); o.SkipIntro = On("SkipIntro");
    }

    // ---- DLC ----
    void WireDlc()
    {
        Btn("BrowseDlc").Click += delegate { PickFolder(Box("DlcFolder"), "Folder with your DLC packages"); ScanDlc(); };
        Box("DlcFolder").LostFocus += delegate { ScanDlc(); };
        Btn("InstallDlc").Click += delegate { Start(false, setup.InstallDlc); Open("Log"); };
    }

    void ScanDlc()
    {
        if (busy) return;
        setup.ScanDlc(Box("DlcFolder").Text.Trim());
        ShowDlc();
    }

    void ShowDlc()
    {
        var list = Get<StackPanel>("DlcList");
        list.Children.Clear();
        foreach (var k in setup.Packages)
        {
            var chip = new Border
            {
                CornerRadius = new CornerRadius(10), Padding = new Thickness(10, 2, 10, 3),
                Background = Brush(k.State == DlcState.New ? "#C41E2E" : "#342E3A"),
                Child = new TextBlock { Text = k.State == DlcState.New ? "New" : k.State == DlcState.Installed ? "Installed" : "In Single Pack", FontSize = 11 }
            };
            var row = new DockPanel();
            DockPanel.SetDock(chip, Dock.Right);
            row.Children.Add(chip);
            row.Children.Add(new TextBlock { Text = k.Name, VerticalAlignment = VerticalAlignment.Center });
            list.Children.Add(new Border
            {
                Background = (Brush)w.FindResource("Card"), CornerRadius = new CornerRadius(8),
                Padding = new Thickness(16, 10, 12, 10), Margin = new Thickness(0, 0, 0, 8), Child = row
            });
        }
        Text("DlcNote").Text = setup.Packages.Count == 0
            ? (Box("DlcFolder").Text.Trim().Length == 0 ? "Choose the folder with your DLC packages." : "No DLC packages of this game there.")
            : File.Exists(setup.GameExe) ? "The Single Pack holds every pack." : "They can be installed once the game is built.";
        Btn("InstallDlc").IsEnabled = !busy && File.Exists(setup.GameExe) && File.Exists(setup.Sdk) && setup.Packages.Any(k => k.State == DlcState.New);
    }

    // ---- Windows ----
    // The Explorer-style folder window. .NET Framework only wraps the old tree one, so ask Windows itself.
    void PickFolder(TextBox box, string title)
    {
        var dialog = (IFileDialog)new FileOpenDialog();
        try
        {
            uint options; dialog.GetOptions(out options);
            dialog.SetOptions(options | 0x20 | 0x40);  // pick folders, real file system paths only
            dialog.SetTitle(title);
            IShellItem item; var id = typeof(IShellItem).GUID;
            if (Directory.Exists(box.Text) && SHCreateItemFromParsingName(box.Text, IntPtr.Zero, ref id, out item) == 0) dialog.SetFolder(item);
            if (dialog.Show(new WindowInteropHelper(w).Handle) != 0) return;  // cancelled
            string path;
            dialog.GetResult(out item);
            item.GetDisplayName(0x80058000, out path);  // the file system path
            box.Text = path;
        }
        finally { Marshal.ReleaseComObject(dialog); }
    }

    [ComImport, Guid("DC1C5A9C-E88A-4dde-A5A1-60F82A20AEF7")] class FileOpenDialog { }
    // Windows' own interfaces: the methods must stay in this order, the unused ones only hold their place.
    [ComImport, Guid("42f85136-db7e-439c-85f1-e4075d135fc8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IFileDialog
    {
        [PreserveSig] int Show(IntPtr owner);
        void SetFileTypes(); void SetFileTypeIndex(); void GetFileTypeIndex(); void Advise(); void Unadvise();
        void SetOptions(uint options);
        void GetOptions(out uint options);
        void SetDefaultFolder();
        void SetFolder(IShellItem folder);
        void GetFolder(); void GetCurrentSelection(); void SetFileName(); void GetFileName();
        void SetTitle([MarshalAs(UnmanagedType.LPWStr)] string title);
        void SetOkButtonLabel(); void SetFileNameLabel();
        void GetResult(out IShellItem item);
    }
    [ComImport, Guid("43826d1e-e718-42ee-bc55-a1e261c37bfe"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    interface IShellItem
    {
        void BindToHandler(); void GetParent();
        void GetDisplayName(uint form, [MarshalAs(UnmanagedType.LPWStr)] out string name);
    }
    [DllImport("shell32.dll", CharSet = CharSet.Unicode)]
    static extern int SHCreateItemFromParsingName(string path, IntPtr context, ref Guid id, out IShellItem item);

    // A borderless window has no shadow: ask the desktop compositor for one, and for rounded corners
    // on Windows 11 (older Windows ignores it). Not WindowChrome's glass frame, which can crash.
    [StructLayout(LayoutKind.Sequential)]
    struct Margins { public int Left, Right, Top, Bottom; }
    [DllImport("dwmapi.dll")] static extern int DwmSetWindowAttribute(IntPtr window, int attribute, ref int value, int size);
    [DllImport("dwmapi.dll")] static extern int DwmExtendFrameIntoClientArea(IntPtr window, ref Margins margins);
    void Shadow()
    {
        try
        {
            IntPtr h = new WindowInteropHelper(w).Handle;
            int on = 2, round = 2;
            DwmSetWindowAttribute(h, 2, ref on, 4);      // non-client rendering: enabled
            var m = new Margins { Bottom = 1 };
            DwmExtendFrameIntoClientArea(h, ref m);
            DwmSetWindowAttribute(h, 33, ref round, 4);  // Windows 11 corner preference: round
        }
        catch (Exception) { }  // no shadow then
    }
}
