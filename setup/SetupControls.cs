// The setup window's Controls tab: which key, mouse button or controller button does what. They are
// kept as the SDK's own settings in onechanbara.toml: hid.keybind_* (key names, comma separated) and
// hid.pad_remap (the game's button = the controller's).
using System;
using System.Collections.Generic;
using System.Globalization;
using System.Linq;
using System.Runtime.InteropServices;
using System.Text;
using System.Windows;
using System.Windows.Controls;
using System.Windows.Input;
using System.Windows.Interop;
using System.Windows.Threading;

class Controls
{
    // What the SDK calls each input of the Xbox 360 controller. The first PadCount can be moved to
    // another button of the controller; those are also the names in hid.pad_remap.
    public static readonly string[] Inputs =
    {
        "x", "y", "b", "a", "right_shoulder", "left_shoulder", "left_trigger", "right_trigger", "start", "back", "lstick_press", "rstick_press",
        "lstick_up", "lstick_down", "lstick_left", "lstick_right", "rstick_up", "rstick_down", "rstick_left", "rstick_right",
        "dpad_up", "dpad_down", "dpad_left", "dpad_right"
    };
    public const int PadCount = 12;
    // Pairs of them that one key presses together, for the special attacks: X + A and Y + B. In the file
    // the key is on both; here it is on its own, after the inputs.
    static readonly int[][] Pairs = { new[] { 0, 3 }, new[] { 1, 2 } };

    public static readonly string[] MouseLayout =
    {
        "LMB", "E", "F", "Space", "RMB", "MMB,R", "WheelUp,WheelDown,Q", "Shift", "Return,Escape", "Tab", "Z", "V",
        "W", "S", "A", "D", "I", "K", "J", "L", "Up", "Down", "Left", "Right", "X", "C"
    };
    // The SDK's own, used when the file names none, and two keys it leaves free for the pairs.
    public static readonly string[] KeyLayout =
    {
        "L", "P", "Quote,Backspace", "Semicolon,Space", "3", "1", "Q,I", "E,O", "X,Return", "Z,Tab", "F", "K",
        "W", "S", "A", "D", "Up", "Down", "Left", "Right", "Shift+Up", "Shift+Down", "Shift+Left", "Shift+Right", "C", "V"
    };

    public string[] Keys = (string[])MouseLayout.Clone();
    public int[] Pad = Enumerable.Range(0, PadCount).ToArray();  // for each input, the button that presses it
    public bool Mouse = true;
    public int MouseSpeed = 100, LeftDead, RightDead;            // percent

    // keyboard: whether playing with it was already on, before the setup had this tab.
    public void Load(Func<string, string> get, bool keyboard)
    {
        bool set = keyboard || get("onechanbara.mouse_camera") != null || Inputs.Any(n => get("hid.keybind_" + n) != null);
        Keys = (string[])MouseLayout.Clone();
        if (set)
        {
            var keys = Inputs.Select((n, i) => (get("hid.keybind_" + n) ?? KeyLayout[i]).Replace(" ", "").Split(',')).ToArray();
            var both = Pairs.Select(p => keys[p[0]].Intersect(keys[p[1]]).Where(k => k.Length > 0).ToArray()).ToArray();
            for (int p = 0; p < Pairs.Length; p++)
                foreach (int i in Pairs[p]) keys[i] = keys[i].Except(both[p]).ToArray();
            Keys = keys.Concat(both).Select(k => string.Join(",", k)).ToArray();
        }
        Mouse = set ? get("onechanbara.mouse_camera") == "true" : true;
        int speed;
        MouseSpeed = int.TryParse(get("onechanbara.mouse_sensitivity"), out speed) ? Math.Max(10, Math.Min(400, speed)) : 100;
        LeftDead = Zone(get("hid.left_stick_deadzone"));
        RightDead = Zone(get("hid.right_stick_deadzone"));
        Pad = Enumerable.Range(0, PadCount).ToArray();
        foreach (var pair in (get("hid.pad_remap") ?? "").Split(','))
        {
            var sides = pair.Split('=').Select(s => Array.IndexOf(Inputs, s.Trim(), 0, PadCount)).ToArray();
            if (sides.Length == 2 && sides[0] >= 0 && sides[1] >= 0) Pad[sides[0]] = sides[1];
        }
    }
    static int Zone(string text)
    {
        double v;
        return double.TryParse(text, NumberStyles.Float, CultureInfo.InvariantCulture, out v) ? (int)Math.Round(Math.Max(0, Math.Min(0.5, v)) * 100) : 0;
    }

    public void Save(Action<string, string> set)
    {
        for (int i = 0; i < Inputs.Length; i++)
        {
            var keys = new[] { Keys[i] }.Concat(Keys.Skip(Inputs.Length).Where((k, p) => Pairs[p].Contains(i)));
            set("hid.keybind_" + Inputs[i], "'" + string.Join(",", keys.Where(k => k.Length > 0)) + "'");
        }
        set("onechanbara.mouse_camera", Mouse ? "true" : "false");
        set("onechanbara.mouse_sensitivity", MouseSpeed.ToString());
        set("hid.left_stick_deadzone", (LeftDead / 100.0).ToString("0.0#", CultureInfo.InvariantCulture));
        set("hid.right_stick_deadzone", (RightDead / 100.0).ToString("0.0#", CultureInfo.InvariantCulture));
        set("hid.pad_remap", "'" + string.Join(",", Enumerable.Range(0, PadCount).Where(i => Pad[i] != i).Select(i => Inputs[i] + "=" + Inputs[Pad[i]])) + "'");
    }

    // Puts one key on an input. Another input that had it gets this one's old keys, or only loses the
    // key if it has others. Returns that input, or -1.
    public int SetKey(int input, string key)
    {
        string old = Keys[input];
        Keys[input] = key;
        for (int i = 0; i < Keys.Length; i++)
        {
            var keys = Keys[i].Split(',').ToList();
            if (i == input || !keys.Remove(key)) continue;
            Keys[i] = keys.Count > 0 ? string.Join(",", keys) : old;
            return i;
        }
        return -1;
    }
    public int SetPad(int input, int button)
    {
        int other = Array.IndexOf(Pad, button);
        if (other >= 0) Pad[other] = Pad[input];
        Pad[input] = button;
        return other == input ? -1 : other;
    }

    // ---- keys ----
    // Names by position on the keyboard, as the game reads them: what a US keyboard has there.
    static readonly string[] ByPosition =  // scan codes from 1
        ("Escape 1 2 3 4 5 6 7 8 9 0 Minus Plus Backspace Tab Q W E R T Y U I O P LBracket RBracket Return Control A S D F G H J K L " +
         "Semicolon Quote Backtick Shift Backslash Z X C V B N M Comma Period Slash Shift NumpadStar Alt Space CapsLock F1 F2 F3 F4 F5 " +
         "F6 F7 F8 F9 F10 - ScrollLock Numpad7 Numpad8 Numpad9 NumpadMinus Numpad4 Numpad5 Numpad6 NumpadPlus Numpad1 Numpad2 " +
         "Numpad3 Numpad0 - - - - F11 F12").Split(' ');
    static readonly Dictionary<int, string> Extended = new Dictionary<int, string>
    {
        { 0x1C, "Return" }, { 0x1D, "Control" }, { 0x35, "NumpadSlash" }, { 0x38, "Alt" }, { 0x47, "Home" }, { 0x48, "Up" },
        { 0x49, "PageUp" }, { 0x4B, "Left" }, { 0x4D, "Right" }, { 0x4F, "End" }, { 0x50, "Down" }, { 0x51, "PageDown" },
        { 0x52, "Insert" }, { 0x53, "Delete" }, { 0x45, "NumLock" }
    };
    // The keys that open the game's overlays.
    static readonly string[] Taken = { "F3", "F4", "F7", "Backtick" };

    // The name of a key from its window message, null if it can't be used.
    public static string KeyName(int scan, bool extended)
    {
        string name;
        if (extended) return Extended.TryGetValue(scan, out name) ? name : null;
        name = scan >= 1 && scan <= ByPosition.Length ? ByPosition[scan - 1] : "-";
        return name == "-" || Taken.Contains(name) ? null : name;
    }

    static readonly Dictionary<string, string> Shown = new Dictionary<string, string>
    {
        { "LMB", "Left click" }, { "RMB", "Right click" }, { "MMB", "Middle click" }, { "Mouse4", "Mouse 4" }, { "Mouse5", "Mouse 5" },
        { "Wheel", "Wheel" }, { "WheelUp", "Wheel up" }, { "WheelDown", "Wheel down" },
        { "Return", "Enter" }, { "Escape", "Esc" }, { "Control", "Ctrl" }, { "Up", "\u2191" }, { "Down", "\u2193" }, { "Left", "\u2190" },
        { "Right", "\u2192" }, { "PageUp", "Page Up" }, { "PageDown", "Page Down" }, { "CapsLock", "Caps Lock" },
        { "ScrollLock", "Scroll Lock" }, { "NumLock", "Num Lock" }, { "NumpadStar", "Num *" }, { "NumpadPlus", "Num +" },
        { "NumpadMinus", "Num -" }, { "NumpadSlash", "Num /" }
    };
    // What the key is called on the player's own keyboard.
    static string Show(string key)
    {
        int plus = key.LastIndexOf('+');
        if (plus > 0) return key.Substring(0, plus).Replace("+", " + ") + " + " + Show(key.Substring(plus + 1));
        string shown;
        if (Shown.TryGetValue(key, out shown)) return shown;
        if (key.StartsWith("Numpad")) return "Num " + key.Substring(6);
        int scan = Array.IndexOf(ByPosition, key) + 1;
        bool prints = key.Length == 1 || new[] { "Minus", "Plus", "LBracket", "RBracket", "Semicolon", "Quote", "Backslash", "Comma", "Period", "Slash" }.Contains(key);
        uint c = scan > 0 && prints ? MapVirtualKey(MapVirtualKey((uint)scan, 1), 2) & 0xFFFF : 0;
        return c > 32 ? char.ToUpper((char)c).ToString() : key;
    }
    public static string ShowKeys(string keys)
    {
        return keys.Length == 0 ? "None" : string.Join(" / ", keys.Replace("WheelUp,WheelDown", "Wheel").Split(',').Select(Show));
    }
    [DllImport("user32.dll", EntryPoint = "MapVirtualKeyW")] static extern uint MapVirtualKey(uint code, uint type);

    // ---- controller ----
    public static readonly string[] Buttons = { "X", "Y", "B", "A", "RB", "LB", "LT", "RT", "Start", "Back", "L stick press", "R stick press" };
    static readonly int[] Bits = { 0x4000, 0x8000, 0x2000, 0x1000, 0x200, 0x100, 0, 0, 0x10, 0x20, 0x40, 0x80 };

    [StructLayout(LayoutKind.Sequential)]
    struct PadState { public uint Packet; public ushort Buttons; public byte Left, Right; public short LX, LY, RX, RY; }
    [DllImport("xinput1_4.dll")] static extern int XInputGetState(int user, out PadState state);

    // The buttons down on any controller, one bit for each of Buttons.
    public static int Held()
    {
        int held = 0;
        for (int user = 0; user < 4; user++)
        {
            PadState s;
            if (XInputGetState(user, out s) != 0) continue;
            for (int i = 0; i < PadCount; i++)
                if ((s.Buttons & Bits[i]) != 0 || i == 6 && s.Left > 100 || i == 7 && s.Right > 100) held |= 1 << i;
        }
        return held;
    }
}

partial class SetupWindow
{
    // What each input does, in the order of Controls.Inputs, then the pairs.
    static readonly string[] Actions =
    {
        "Attack", "Kick", "Special", "Evade", "Lock on", "Reload, clean", "Change weapon", "Right trigger",
        "Pause", "Items", "L stick press", "R stick press", "Forward", "Back", "Left", "Right",
        "Camera up", "Camera down", "Camera left", "Camera right", "D-pad up", "Status (D-pad)", "Map (D-pad)", "D-pad right",
        "Special attack 1", "Special attack 2"
    };

    int listening = -1;   // the input waiting for its new key or button
    int focused = -1;     // the last one that did, to keep the keyboard focus there
    bool released;        // no controller button was down since
    readonly DispatcherTimer padTimer = new DispatcherTimer { Interval = TimeSpan.FromMilliseconds(25) };
    bool ForPad { get { return On("ForPad"); } }

    void WireControls()
    {
        var c = setup.Options.Controls;
        Get<RadioButton>("ForKeys").IsChecked = true;
        foreach (var n in new[] { "ForKeys", "ForPad" }) Get<RadioButton>(n).Checked += delegate { StopListening(); ShowControls(); };
        Get<RadioButton>("LayoutMouse").Click += delegate { UseLayout(Controls.MouseLayout, true); };
        Get<RadioButton>("LayoutKeys").Click += delegate { UseLayout(Controls.KeyLayout, false); };
        Btn("ResetPad").Click += delegate { StopListening(); c.Pad = Enumerable.Range(0, Controls.PadCount).ToArray(); ShowControls(); };
        Value("LeftDead", "LeftDeadText", v => v + "%");
        Value("RightDead", "RightDeadText", v => v + "%");
        Value("MouseSpeed", "MouseSpeedText", v => v + "%");
        Get<Slider>("LeftDead").ValueChanged += (s, e) => c.LeftDead = (int)Math.Round(e.NewValue);
        Get<Slider>("RightDead").ValueChanged += (s, e) => c.RightDead = (int)Math.Round(e.NewValue);
        Get<Slider>("MouseSpeed").ValueChanged += (s, e) => c.MouseSpeed = (int)Math.Round(e.NewValue);
        Get<CheckBox>("MouseCam").Click += delegate { c.Mouse = On("MouseCam"); ShowControls(); };
        Get<CheckBox>("Keyboard").Click += delegate { ShowControls(); };
        Hints(Get<Grid>("Controls"), "KeyHint");

        var pick = Get<StackPanel>("PadPick");
        pick.Children.Add(new TextBlock { Text = "Press a button on your controller, or pick it:", VerticalAlignment = VerticalAlignment.Center, Margin = new Thickness(0, 0, 10, 0) });
        for (int i = 0; i < Controls.PadCount; i++)
        {
            int button = i;
            var b = new Button { Content = Controls.Buttons[i].Replace(" stick press", " stick"), Style = (Style)w.FindResource("Key"), Width = double.NaN, MinWidth = 32, Margin = new Thickness(0, 0, 5, 0) };
            b.Click += delegate { if (listening >= 0) Take(button); };
            pick.Children.Add(b);
        }

        // While waiting, the next key or click is the answer, whatever it would do in the window.
        ComponentDispatcher.ThreadPreprocessMessage += (ref MSG m, ref bool handled) =>
        {
            if (listening < 0 || m.message != 0x100 && m.message != 0x104) return;  // WM_KEYDOWN, WM_SYSKEYDOWN
            handled = true;
            long l = m.lParam.ToInt64();
            if ((l >> 30 & 1) != 0) return;  // held since before
            int scan = (int)(l >> 16 & 0xFF);
            string key = Controls.KeyName(scan, (l >> 24 & 1) != 0);
            if (key == "Escape") { StopListening(); return; }
            if (ForPad) return;
            if (key == null) Text("KeyHint").Text = "That key can't be used: try another, or Esc to cancel.";
            else Take(key);
        };
        w.PreviewMouseDown += (s, e) =>
        {
            if (listening < 0 || ForPad) return;
            e.Handled = true;
            Take(new[] { "LMB", "MMB", "RMB", "Mouse4", "Mouse5" }[(int)e.ChangedButton]);
        };
        w.PreviewMouseWheel += (s, e) =>
        {
            if (listening < 0 || ForPad) return;
            e.Handled = true;
            Take(e.Delta > 0 ? "WheelUp" : "WheelDown");
        };
        w.Deactivated += delegate { StopListening(); };
        padTimer.Tick += delegate
        {
            int held = 0;
            try { held = Controls.Held(); }
            catch (Exception) { padTimer.Stop(); }  // no XInput: the list still works
            if (held == 0) released = true;
            else if (released) Take(Enumerable.Range(0, Controls.PadCount).First(i => (held >> i & 1) != 0));
        };
    }

    void UseLayout(string[] layout, bool mouse)
    {
        StopListening();
        var c = setup.Options.Controls;
        c.Keys = (string[])layout.Clone();
        c.Mouse = mouse;
        Turn("Keyboard", true);
        ShowControls();
    }

    void Listen(int input)
    {
        listening = focused = input;
        released = false;
        ShowControls();
        if (ForPad) padTimer.Start();
        else Text("KeyHint").Text = "Press a key or mouse button, or turn the wheel, for " + Actions[input] + ". Esc cancels.";
    }
    void StopListening()
    {
        if (listening < 0) return;
        listening = -1;
        padTimer.Stop();
        ShowControls();
    }
    void Take(string key)
    {
        int input = listening, other = setup.Options.Controls.SetKey(input, key);
        StopListening();
        Text("KeyHint").Text = Actions[input] + " is now " + Controls.ShowKeys(key) + "." +
            (other < 0 ? "" : " " + Actions[other] + " is now " + Controls.ShowKeys(setup.Options.Controls.Keys[other]) + ".");
    }
    void Take(int button)
    {
        var c = setup.Options.Controls;
        int input = listening, other = c.SetPad(input, button);
        StopListening();
        Text("KeyHint").Text = Actions[input] + " is now " + Controls.Buttons[button] + "." +
            (other < 0 ? "" : " " + Actions[other] + " is now " + Controls.Buttons[c.Pad[other]] + ".");
    }

    void ShowControls()
    {
        var c = setup.Options.Controls;
        bool pad = ForPad;
        if (!Get<Grid>("Controls").IsKeyboardFocusWithin) focused = -1;
        Get<Slider>("LeftDead").Value = c.LeftDead;
        Get<Slider>("RightDead").Value = c.RightDead;
        Get<Slider>("MouseSpeed").Value = c.MouseSpeed;
        Turn("MouseCam", c.Mouse);
        Get<UIElement>("MouseCam").IsEnabled = Get<UIElement>("Coop").IsEnabled = On("Keyboard");
        Get<UIElement>("MouseSpeed").IsEnabled = On("Keyboard") && c.Mouse;
        Turn(c.Mouse && c.Keys.SequenceEqual(Controls.MouseLayout) ? "LayoutMouse"
             : !c.Mouse && c.Keys.SequenceEqual(Controls.KeyLayout) ? "LayoutKeys" : "LayoutOwn", true);
        Visible("KeyBar", !pad); Visible("MouseCard", !pad); Visible("ResetPad", pad); Visible("Sticks", pad);
        Visible("PadPick", pad && listening >= 0); Visible("KeyHint", !pad || listening < 0);
        Text("KeyHint").Text = pad || On("Keyboard") ? "Click a button, then press what you want to use instead."
            : "The keyboard and mouse are off. Pick a layout, or turn on Use them to play.";

        Rows("Keys0", "FIGHT", 0, 8);
        if (!pad) Rows("Keys0", null, 24, 26);
        if (pad) { Get<StackPanel>("Keys1").Children.Clear(); Rows("Keys2", "OTHER BUTTONS", 8, 12); }
        else { Rows("Keys1", "MOVE, CAMERA, D-PAD", 12, 24); Rows("Keys2", "OTHER", 8, 12); }
    }

    void Rows(string panel, string title, int from, int to)
    {
        var c = setup.Options.Controls;
        bool pad = ForPad;
        var list = Get<StackPanel>(panel);
        if (title != null) list.Children.Clear();
        if (title != null) list.Children.Add(new TextBlock { Text = title, Style = (Style)w.FindResource("Section"), Margin = new Thickness(0, 0, 0, 5) });
        for (int i = from; i < to; i++)
        {
            int input = i;
            string now = i == listening ? "Press…" : pad ? Controls.Buttons[c.Pad[i]] : Controls.ShowKeys(c.Keys[i]);
            var key = new Button { Content = now, Style = (Style)w.FindResource("Key"), Tag = i == listening ? "listening" : null, IsEnabled = pad || On("Keyboard") };
            key.Click += delegate { Listen(input); };
            System.Windows.Automation.AutomationProperties.SetName(key, Actions[i] + ": " + now);
            var row = new DockPanel { Height = 29 };
            DockPanel.SetDock(key, Dock.Right);
            row.Children.Add(key);
            var label = new TextBlock { Text = Actions[i], VerticalAlignment = VerticalAlignment.Center };
            // The game's own prompts show the controller's buttons, so name them for the keyboard too.
            string prompt = i == 24 ? "X + A" : i == 25 ? "Y + B" : i < 8 && Actions[i] != "Right trigger" ? Controls.Buttons[i] : null;
            if (prompt != null)
                label.Inlines.Add(new System.Windows.Documents.Run("  " + prompt) { Foreground = Brush("#968E9E"), FontSize = 11 });
            row.Children.Add(label);
            list.Children.Add(row);
            if (i == focused) key.Focus();
        }
    }
}
