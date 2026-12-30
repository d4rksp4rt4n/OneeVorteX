// OneeVorteX setup: builds the port on the player's own PC, from their own disc. The port can't be
// shared as an exe (the recompiled code is a translation of the game), so this sets up what the
// build needs and runs it: a portable toolchain (get-toolchain.ps1, built in) and the Visual C++
// runtime, the OneeVorteX source, the patched ReXGlue SDK (build-sdk.ps1), the game
// files from the disc image (rexglue vfs dump), the game build (build.ps1) and the options in
// onechanbara.toml. Built by build.bat with the .NET Framework 4 C# compiler that ships with Windows.
// This file is the setup itself and its command line; SetupWindow.cs is the window and
// SetupControls.cs its Controls tab.
using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Linq;
using System.Net;
using System.Security.Cryptography;
using System.Text;
using System.Text.RegularExpressions;
using System.Threading;

[assembly: System.Reflection.AssemblyTitle("OneeVorteX Setup")]
[assembly: System.Reflection.AssemblyDescription("Builds the OneeVorteX PC port from your own game disc")]
[assembly: System.Reflection.AssemblyProduct("OneeVorteX")]
[assembly: System.Reflection.AssemblyCompany("OneeVorteX project")]
[assembly: System.Reflection.AssemblyCopyright("MIT License, github.com/d4rksp4rt4n/OneeVorteX")]
[assembly: System.Reflection.AssemblyVersion(Setup.Version + ".0")]
[assembly: System.Reflection.AssemblyFileVersion(Setup.Version + ".0")]
[assembly: System.Reflection.AssemblyInformationalVersion(Setup.Version)]
[assembly: System.Runtime.Versioning.TargetFramework(".NETFramework,Version=v4.8")]  // per-monitor DPI needs it

// The settings in onechanbara.toml the setup shows (the same ones as the game's own launcher).
class Options
{
    public int Scale = 2;            // 1 to 3: 720p, 1440p, 4K
    public int Filter = 5;           // anisotropic_override: -1 (game default) to 5 (16x)
    public int Upscale;              // 0 bilinear, 1 FSR 1, 2 CAS
    public int FsrSharp = 90, CasSharp;  // percent, each upscaler keeps its own
    public int Aa;                   // 0 off, 1 FXAA, 2 FXAA extreme
    public int Fov = 100, CameraSpeed = 100;  // percent
    public int FrameRate = 60;       // during play
    public int Monitor;              // 0 or 1 the main one, then the others in Windows' order
    public bool MuteBack;            // no sound while another window is in front
    public bool Mips = true, Fast = true, Vsync = true, Fullscreen = true, Spacing = true, Keyboard, Coop, Dof = true, Launcher = true, SkipIntro, WideCamera, PullIn = true;
    public Controls Controls = new Controls();
}

enum DlcState { New, Installed, InBundle }
class Package { public string File, Name; public DlcState State; }

class Setup
{
    public const string Version = "2.0.1";
    const string RepoUrl = "https://github.com/d4rksp4rt4n/OneeVorteX.git";
    // SHA-1 of the supported default.xex after its header (the header differs between dumps).
    const string XexImageSha1 = "CB2CED07372D5F55745F4666B7D5F073B2A948ED";
    public const string MsLicense = "https://go.microsoft.com/fwlink/?LinkId=2086102";
    const long NeededBytes = 20L << 30;  // disc files, SDK and game builds

    // Where the setup's exe is; setup.log goes there.
    static readonly string Here = Path.GetDirectoryName(System.Reflection.Assembly.GetExecutingAssembly().Location);

    // Where things go: <root>\OneeVorteX (source), <root>\tools (SDK), <root>\default.xex and Media (game).
    // Run from the source's setup folder, the root is the folder above the source.
    public string Root { get; private set; }
    public string Repo { get; private set; }
    public readonly bool InRepo;
    public string Toolchain { get { return Path.Combine(Root, @"tools\toolchain"); } }
    public string Sdk { get { return Path.Combine(Root, @"tools\rexglue-src\out\install\win-amd64\bin\rexglue.exe"); } }
    string Xex { get { return Path.Combine(Root, "default.xex"); } }
    string Media { get { return Path.Combine(Root, "Media"); } }
    public string GameExe { get { return Path.Combine(Repo, @"out\build\win-amd64\RelWithDebInfo\onechanbara.exe"); } }
    string ConfigFile { get { return Path.Combine(Path.GetDirectoryName(GameExe), "onechanbara.toml"); } }
    public readonly Options Options = new Options();

    // RecompLauncher (and anyone without the window): --prepare sets up and builds, printing
    // "progress <0..1> <text>" lines; --play starts the built game and returns its exit code.
    static TextWriter cli;
    public static readonly bool Launcher = Environment.GetEnvironmentVariable("RECOMPLAUNCHER") == "1";
    static bool acceptMs;

    // Set by the window; unused from the command line.
    public Action<string> Logged;                // a line for its log (any thread)
    public Action<int> Step = i => { };          // which of the five build steps started (any thread)
    public Func<bool> AskLicense;                // ask the player to accept Microsoft's license
    public Action<Action> OnUi = a => a();       // run on the window's thread
    public Action Collect;                       // put the window's choices into Options before saving
    public Action DlcChanged = () => { };
    public bool LicenseDeclined;

    [STAThread]
    static int Main(string[] args)
    {
        bool prepare = args.Contains("--prepare"), playCli = args.Contains("--play");
        if (!prepare && !playCli) return ShowWindow();
        cli = TextWriter.Synchronized(new StreamWriter(Console.OpenStandardOutput(), new UTF8Encoding(false)) { AutoFlush = true });
        try { return prepare ? new Setup().Prepare(args) : new Setup().PlayAndWait(args.Where(a => a != "--play")); }
        catch (Exception e) { cli.WriteLine("Error: " + e.Message); return 1; }
    }
    static int ShowWindow() { SetupWindow.Run(new Setup()); return 0; }  // apart, so the command line loads no UI
    static string Arg(string[] args, string name)
    {
        var a = args.FirstOrDefault(x => x.StartsWith(name + "="));
        return a == null ? null : a.Substring(name.Length + 1).Trim('"');
    }
    static void Progress(double at, string text)
    {
        if (cli != null) cli.WriteLine("progress " + at.ToString("0.00", System.Globalization.CultureInfo.InvariantCulture) + " " + text);
    }

    Setup()
    {
        string up = Path.GetDirectoryName(Here);
        InRepo = up != null && File.Exists(Path.Combine(up, "onechanbara_manifest.toml"));
        Repo = InRepo ? up : Path.Combine(Here, "OneeVorteX");
        Root = InRepo ? Path.GetDirectoryName(up) : Here;
        LoadOptions();
    }

    // Another folder for the source, the tools and the game; false if it stays as it is.
    public bool SetRoot(string path)
    {
        if (InRepo || string.IsNullOrWhiteSpace(path)) return false;
        string full;
        try { full = Path.GetFullPath(path.Trim()); } catch { return false; }
        if (string.Equals(full, Root, StringComparison.OrdinalIgnoreCase)) return false;
        Root = full;
        Repo = Path.Combine(Root, "OneeVorteX");
        LoadOptions();
        return true;
    }

    // Written last by a prepare that worked, with the setup version: a new release builds again.
    string Marker { get { return Path.Combine(Root, ".oneevortex-built"); } }
    int Prepare(string[] args)
    {
        acceptMs = args.Contains("--accept-microsoft-license");
        string disc = Arg(args, "--game");
        try { if (Directory.Exists(Path.Combine(Root, "_disc"))) Directory.Delete(Path.Combine(Root, "_disc"), true); } catch { }  // a stopped run's
        bool built = File.Exists(Marker) && File.ReadAllText(Marker).Trim() == Version && File.Exists(GameExe) && GameReady();
        if (!built)
        {
            File.Delete(Marker);
            if (!InstallTools() || !SetUp(disc)) return 1;
            File.WriteAllText(Marker, Version);
        }
        // DLC packages, one per argument: --dlc1=<file> and so on.
        Packages.Clear();
        foreach (var a in args.Where(x => x.StartsWith("--dlc") && x.Contains("=")))
        {
            string id = a.Substring(2, a.IndexOf('=') - 2), f = Arg(args, "--" + id), name = PackageName(f);
            if (name == null) { cli.WriteLine("wrong-input " + id + " That isn't a DLC package of this game."); return 1; }
            Packages.Add(new Package { File = f, Name = name.Length > 0 ? name : Path.GetFileName(f) });
        }
        MarkDlc();
        bool newDlc = Packages.Any(k => k.State == DlcState.New);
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

    // ---- update check: a newer setup release, or new source commits (Set up and build gets them) ----
    // found(text, url) is called on a background thread; url is null for new source commits.
    public void CheckUpdates(Action<string, string> found)
    {
        var t = new Thread(() =>
        {
            try
            {
                ServicePointManager.SecurityProtocol |= SecurityProtocolType.Tls12;
                string release = GitHub("releases/latest");
                var tag = Regex.Match(release, "\"tag_name\"\\s*:\\s*\"setup-v([0-9.]+)\"");
                var page = Regex.Match(release, "\"html_url\"\\s*:\\s*\"(https://github.com/[^\"]+/releases/tag/[^\"]+)\"");
                if (tag.Success && page.Success && new System.Version(tag.Groups[1].Value) > new System.Version(Version))
                {
                    found("Setup " + tag.Groups[1].Value + " is out: download it", page.Groups[1].Value);
                    return;
                }
                string local = InRepo ? null : LocalHead();
                if (local == null) return;
                var remote = Regex.Match(GitHub("commits/main"), "\"sha\"\\s*:\\s*\"([0-9a-f]{40})\"");
                if (remote.Success && remote.Groups[1].Value != local) found("Game update available: press Set up and build", null);
            }
            catch { }  // offline or rate limited: no notice
        });
        t.IsBackground = true;
        t.Start();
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
            string git = Path.Combine(Repo, ".git"), head = File.ReadAllText(Path.Combine(git, "HEAD")).Trim();
            if (!head.StartsWith("ref: ")) return head;
            string name = head.Substring(5), loose = Path.Combine(git, name.Replace('/', '\\'));
            if (File.Exists(loose)) return File.ReadAllText(loose).Trim();
            var packed = File.ReadAllLines(Path.Combine(git, "packed-refs")).FirstOrDefault(l => l.EndsWith(" " + name));
            return packed == null ? null : packed.Split(' ')[0];
        }
        catch { return null; }
    }

    // ---- state ----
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
    public bool ToolchainReady()
    {
        return new[] { "llvm", "xwin", "cmake", "ninja", "git", "python", "msvc" }.All(d => File.Exists(Path.Combine(Toolchain, d, ".done")));
    }
    // The game needs the Visual C++ runtime at least as new as the one it's built with.
    public static bool RuntimeReady()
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

    public bool GameReady() { return File.Exists(Xex) && Directory.Exists(Media) && XexSupported(Xex); }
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

    // ---- running things ----
    StreamWriter logFile;
    readonly object logLock = new object();
    public void Log(string line)
    {
        if (line == null) return;
        if (cli != null) cli.WriteLine(line);
        else if (Logged != null) Logged(line);
        // setup.log next to the setup, for reports.
        lock (logLock) try
        {
            if (logFile == null)
                logFile = new StreamWriter(Path.Combine(Here, "setup.log"), true) { AutoFlush = true };
            logFile.WriteLine(DateTime.Now.ToString("yyyy-MM-dd HH:mm:ss ") + line);
        }
        catch { }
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
        return Run("powershell.exe", "-NoProfile -ExecutionPolicy Bypass -File \"" + Path.Combine(Repo, script) + "\" " + args, Repo);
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
    public bool InstallTools()
    {
        Step(0);
        LicenseDeclined = false;
        if (!ToolchainReady())
        {
            bool accepted = acceptMs;
            if (cli == null) accepted = AskLicense();
            if (!accepted) { LicenseDeclined = true; Log("The build tools need Microsoft's license accepted (" + MsLicense + ")."); return false; }
            // The script that fetches the toolchain is built into the setup; from <root>\tools it fills <root>\tools\toolchain.
            string script = Path.Combine(Root, @"tools\get-toolchain.ps1");
            Directory.CreateDirectory(Path.GetDirectoryName(script));
            using (var st = typeof(Setup).Assembly.GetManifestResourceStream("get-toolchain.ps1"))
            using (var f = File.Create(script)) st.CopyTo(f);
            Log("Downloading the build tools (about 1.6 GB)...");
            Progress(0.05, "Downloading the build tools (about 1.6 GB)");
            if (Run("powershell.exe", "-NoProfile -ExecutionPolicy Bypass -File \"" + script + "\" -AcceptMicrosoftLicense", Root) != 0 || !ToolchainReady())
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

    // disc: the disc image or extracted disc folder; only read while the game files aren't there yet.
    public bool SetUp(string disc)
    {
        if (!ToolchainReady() || !RuntimeReady()) { Log("Install the build tools first."); return false; }
        Directory.CreateDirectory(Root);
        var drive = new DriveInfo(Path.GetPathRoot(Root));
        if (!File.Exists(GameExe) && drive.AvailableFreeSpace < NeededBytes)
            Log("Warning: " + drive.Name + " has " + (drive.AvailableFreeSpace >> 30) + " GB free; the setup needs about 20 GB.");

        // Source: without the window, the release's own tag, so the build matches the release.
        Step(1);
        Progress(0.30, "Getting the OneeVorteX source");
        string tag = "setup-v" + Version;
        if (!File.Exists(Path.Combine(Repo, "onechanbara_manifest.toml")))
        {
            if (Directory.Exists(Repo) && Directory.EnumerateFileSystemEntries(Repo).Any())
            { Log(Repo + " exists but isn't the OneeVorteX source. Move it away or pick another folder."); return false; }
            Log("Downloading the OneeVorteX source...");
            if (Run(Git(), "clone " + (cli != null ? "--branch " + tag + " " : "") + RepoUrl + " \"" + Repo + "\"", Root) != 0) return false;
        }
        else if (cli != null && !InRepo)
        {
            Log("Updating the source to " + tag + "...");
            if (Run(Git(), "-C \"" + Repo + "\" fetch --tags --force origin", Root) != 0 ||
                Run(Git(), "-C \"" + Repo + "\" checkout --force " + tag, Root) != 0) return false;
        }
        else if (!InRepo)
        {
            Log("Updating the source...");
            if (Run(Git(), "-C \"" + Repo + "\" pull --ff-only", Root) != 0) Log("Couldn't update the source; building the one there.");
        }

        // SDK: every time, so an updated source's new patches get in (nothing to do takes seconds).
        {
            Step(2);
            Progress(0.35, File.Exists(Sdk) ? "Updating the ReXGlue SDK" : "Building the ReXGlue SDK (first time, about 10 minutes)");
            DropMovedCache(Path.Combine(Root, @"tools\rexglue-src"));
            Log(File.Exists(Sdk) ? "Updating the ReXGlue SDK..." : "Building the ReXGlue SDK...");
            if (RunScript("build-sdk.ps1", "") != 0 || !File.Exists(Sdk)) return false;
        }

        // Game files
        Step(3);
        Progress(0.55, "Checking your game files");
        if (!GameReady() && !ExtractGame(disc)) return false;

        // Game
        Step(4);
        Progress(0.62, "Building the game (first time, 10 to 30 minutes)");
        DropMovedCache(Repo);
        Log("Building the game...");
        if (RunScript("build.ps1", "relwithdebinfo") != 0 || !File.Exists(GameExe)) return false;

        string error = null;
        OnUi(() => error = SaveOptions());
        if (error != null) { Log(error); return false; }
        OnUi(() => { MarkDlc(); DlcChanged(); });
        Log("Ready: press Play.");
        return true;
    }

    // A disc image is extracted; a folder with default.xex and Media (an extracted disc) is copied.
    bool ExtractGame(string iso)
    {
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
        string temp = Path.Combine(Root, "_disc");
        if (Directory.Exists(temp)) Directory.Delete(temp, true);
        Log("Extracting the disc image...");
        if (Run(Sdk, "vfs dump \"" + iso + "\" \"" + temp + "\"", Root) != 0) return false;
        string xex = Path.Combine(temp, "default.xex");
        if (!File.Exists(xex) || !Directory.Exists(Path.Combine(temp, "Media")))
        { Directory.Delete(temp, true); return WrongGame("That image has no default.xex and Media: is it the game disc?"); }
        if (!XexSupported(xex))
        { Directory.Delete(temp, true); return WrongGame("This disc isn't the supported release (Onechanbara: Bikini Samurai Squad, Xbox 360, title 445007EA)."); }
        File.Copy(xex, Xex, true);
        MoveTree(Path.Combine(temp, "Media"), Media);
        Directory.Delete(temp, true);
        Log("Game files are in " + Root + ".");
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
    public readonly List<Package> Packages = new List<Package>();
    const uint TitleId = 0x445007EA;
    // The "Single Pack" bundle holds every pack; installing both lists each item twice.
    const string Bundle = "0E41D24F6DF2392835CE40B32CE630F900222C0444";
    string ContentDir { get { return Path.Combine(Path.GetDirectoryName(GameExe), @"user\0000000000000000\445007EA\00000002"); } }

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

    public void ScanDlc(string dir)
    {
        Packages.Clear();
        if (dir.Length > 0 && Directory.Exists(dir))
        {
            foreach (var f in Directory.EnumerateFiles(dir, "*", SearchOption.AllDirectories))
            {
                string name = PackageName(f);
                if (name != null && !Packages.Any(k => Path.GetFileName(k.File) == Path.GetFileName(f)))
                    Packages.Add(new Package { File = f, Name = name.Length > 0 ? name : Path.GetFileName(f) });
            }
        }
        MarkDlc();
    }
    void MarkDlc()
    {
        bool bundle = Packages.Any(k => Path.GetFileName(k.File) == Bundle) || Directory.Exists(Path.Combine(ContentDir, Bundle));
        foreach (var k in Packages)
        {
            string id = Path.GetFileName(k.File);
            k.State = Directory.Exists(Path.Combine(ContentDir, id)) ? DlcState.Installed
                    : bundle && id != Bundle ? DlcState.InBundle : DlcState.New;
        }
        Packages.Sort((a, b) => string.Compare(a.Name, b.Name, StringComparison.OrdinalIgnoreCase));
    }

    public bool InstallDlc()
    {
        var todo = Packages.Where(k => k.State == DlcState.New).ToList();
        Directory.CreateDirectory(ContentDir);
        foreach (var k in todo)
        {
            Log("Installing " + k.Name + "...");
            string dest = Path.Combine(ContentDir, Path.GetFileName(k.File));
            if (Run(Sdk, "vfs dump \"" + k.File + "\" \"" + dest + "\"", Root) != 0)
            {
                try { if (Directory.Exists(dest)) Directory.Delete(dest, true); } catch { }
                OnUi(() => { MarkDlc(); DlcChanged(); });
                return false;
            }
        }
        OnUi(() => { MarkDlc(); DlcChanged(); });
        Log("DLC installed.");
        return true;
    }

    // ---- options (onechanbara.toml next to the game) ----
    void LoadOptions()
    {
        var lines = File.Exists(ConfigFile) ? File.ReadAllLines(ConfigFile).ToList() : new List<string>();
        var o = Options;
        int s, a, v;
        if (!int.TryParse(Get(lines, "gpu", "resolution_scale_x"), out s)) s = 2;
        if (!int.TryParse(Get(lines, "gpu", "anisotropic_override"), out a)) a = 5;
        o.Scale = Math.Max(1, Math.Min(3, s));
        o.Filter = Math.Max(-1, Math.Min(5, a));
        o.Mips = Get(lines, "gpu.xenos", "generate_missing_mips") != "false";
        o.Fast = Get(lines, "gpu.xenos", "resolve_to_textures") != "false";
        string fx = Get(lines, "gpu.xenos", "present_effect");
        if (int.TryParse(Get(lines, "gpu.xenos", "present_fsr_sharpness_reduction"), out v))
            o.FsrSharp = (100 - Math.Min(200, Math.Max(0, v)) / 2 + 5) / 10 * 10;
        if (int.TryParse(Get(lines, "gpu.xenos", "present_cas_sharpness"), out v))
            o.CasSharp = (Math.Min(100, Math.Max(0, v)) + 5) / 10 * 10;
        o.Upscale = fx == "fsr" ? 1 : fx == "cas" ? 2 : 0;
        string fxaa = Get(lines, "gpu.xenos", "swap_post_effect");
        o.Aa = fxaa == "fxaa" ? 1 : fxaa == "fxaa_extreme" ? 2 : 0;
        o.Vsync = Get(lines, "gpu", "vsync") != "false";
        o.Fullscreen = Get(lines, "ui", "fullscreen") != "false";
        o.Monitor = int.TryParse(Get(lines, "ui", "monitor"), out v) ? Math.Max(0, Math.Min(16, v)) : 0;
        o.FrameRate = int.TryParse(Get(lines, "onechanbara", "frame_rate"), out v) ? Math.Max(60, Math.Min(144, v)) : 60;
        o.MuteBack = Get(lines, "apu", "mute_unfocused") == "true";
        o.Spacing = Get(lines, "onechanbara", "proportional_text") != "false";
        o.Keyboard = Get(lines, "hid", "mnk_mode") == "true";
        o.Coop = Get(lines, "hid", "mnk_own_user") == "true";
        o.Dof = Get(lines, "onechanbara", "depth_of_field") != "false";
        o.Launcher = Get(lines, "onechanbara", "show_launcher") != "false";
        o.SkipIntro = Get(lines, "onechanbara", "skip_intro") == "true";
        o.Fov = Percent(Get(lines, "onechanbara", "fov_scale"), 150);
        o.CameraSpeed = Percent(Get(lines, "onechanbara", "camera_speed"), 200);
        o.WideCamera = Get(lines, "onechanbara", "wide_camera_range") == "true";
        o.PullIn = Get(lines, "onechanbara", "camera_pull_in") != "false";
        o.Controls.Load(name => { int dot = name.IndexOf('.'); return Get(lines, name.Substring(0, dot), name.Substring(dot + 1)); }, o.Keyboard);
    }
    static int Percent(string value, int max)
    {
        int v;
        if (!int.TryParse(value, out v)) v = 100;
        return Math.Max(50, Math.Min(max, v));
    }
    // Writes the options; returns an error message or null.
    public string SaveOptions()
    {
        try
        {
            if (!File.Exists(GameExe)) return null;
            if (Collect != null) Collect();
            var o = Options;
            string template = Path.Combine(Repo, @"config\onechanbara.toml");
            var lines = File.Exists(ConfigFile) ? File.ReadAllLines(ConfigFile).ToList()
                      : File.Exists(template) ? File.ReadAllLines(template).ToList() : new List<string>();
            Set(lines, "gpu", "resolution_scale_x", o.Scale.ToString());
            Set(lines, "gpu", "resolution_scale_y", o.Scale.ToString());
            Set(lines, "gpu", "anisotropic_override", o.Filter.ToString());
            Set(lines, "gpu", "vsync", o.Vsync ? "true" : "false");
            Set(lines, "gpu.xenos", "generate_missing_mips", o.Mips ? "true" : "false");
            Set(lines, "gpu.xenos", "resolve_to_textures", o.Fast ? "true" : "false");
            Set(lines, "gpu.xenos", "present_effect", "'" + new[] { "bilinear", "fsr", "cas" }[o.Upscale] + "'");
            Set(lines, "gpu.xenos", "present_fsr_sharpness_reduction", ((100 - o.FsrSharp) * 2).ToString());
            Set(lines, "gpu.xenos", "present_cas_sharpness", o.CasSharp.ToString());
            Set(lines, "gpu.xenos", "swap_post_effect", "'" + new[] { "none", "fxaa", "fxaa_extreme" }[o.Aa] + "'");
            Set(lines, "ui", "fullscreen", o.Fullscreen ? "true" : "false");
            Set(lines, "ui", "monitor", o.Monitor.ToString());
            Set(lines, "onechanbara", "frame_rate", o.FrameRate.ToString());
            Set(lines, "apu", "mute_unfocused", o.MuteBack ? "true" : "false");
            Set(lines, "onechanbara", "proportional_text", o.Spacing ? "true" : "false");
            Set(lines, "hid", "mnk_mode", o.Keyboard ? "true" : "false");
            Set(lines, "hid", "mnk_own_user", o.Coop ? "true" : "false");
            Set(lines, "onechanbara", "depth_of_field", o.Dof ? "true" : "false");
            Set(lines, "onechanbara", "show_launcher", o.Launcher ? "true" : "false");
            Set(lines, "onechanbara", "skip_intro", o.SkipIntro ? "true" : "false");
            Set(lines, "onechanbara", "fov_scale", o.Fov.ToString());
            Set(lines, "onechanbara", "camera_speed", o.CameraSpeed.ToString());
            Set(lines, "onechanbara", "wide_camera_range", o.WideCamera ? "true" : "false");
            Set(lines, "onechanbara", "camera_pull_in", o.PullIn ? "true" : "false");
            o.Controls.Save((name, value) => { int dot = name.IndexOf('.'); Set(lines, name.Substring(0, dot), name.Substring(dot + 1), value); });
            Set(lines, "title", "game_root", "'" + Root.Replace('\\', '/') + "'");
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

    // ---- the game ----
    public void Play()
    {
        string error = SaveOptions();
        if (error != null) { Log(error); return; }
        Launch("--play");
    }
    // The copies of the saves the game makes as it starts (src/save_backup.cpp).
    public void OpenBackups() { OpenFolder(Path.Combine(Path.GetDirectoryName(GameExe), @"user\backups")); }
    // Replacement game files (src/mods.cpp).
    public void OpenMods() { OpenFolder(Path.Combine(Root, "mods")); }
    // The game's textures as DDS files, in Root\textures (src/textures.cpp).
    public bool ExportTextures()
    {
        if (!GameHas("export-textures")) return false;
        if (Run(GameExe, "\"--export-textures=" + Root.Replace('\\', '/') + "\"", Path.GetDirectoryName(GameExe)) != 0) return false;
        OpenFolder(Path.Combine(Root, "textures"));
        return true;
    }
    // The game's English text as Root\text.po, to translate (src/translation.cpp). Keeps one that is there.
    public bool ExportText()
    {
        string file = Path.Combine(Root, "text.po");
        if (!GameHas("export-text")) return false;
        if (Run(GameExe, "\"--export-text=" + file.Replace('\\', '/') + "\"", Path.GetDirectoryName(GameExe)) != 0) return false;
        Process.Start("explorer.exe", "/select,\"" + file + "\"");
        return true;
    }
    // A game built before it had the option would just start.
    bool GameHas(string option)
    {
        if (File.Exists(GameExe) && Encoding.ASCII.GetString(File.ReadAllBytes(GameExe)).IndexOf(option + "\0", StringComparison.Ordinal) >= 0) return true;
        Log("Build the game again first: this version of it can't do that yet.");
        return false;
    }
    void OpenFolder(string folder)
    {
        try { Directory.CreateDirectory(folder); Process.Start(folder); }
        catch (Exception e) { Log("Couldn't open " + folder + ": " + e.Message); }
    }
    // OneeVorteX.lnk on the desktop: the game with its launcher, with the game's icon.
    public void MakeShortcut()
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
    public void Launch(string args)
    {
        try { Process.Start(new ProcessStartInfo(GameExe, args) { WorkingDirectory = Path.GetDirectoryName(GameExe) }); }
        catch (Exception e) { Log("Couldn't start the game: " + e.Message); }
    }
}
