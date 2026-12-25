// Pebble Mouse per Windows: riceve via Wi-Fi (UDP) i comandi che il telefono inoltra
// dall'orologio e muove il mouse di Windows. Protocollo: PROTOCOL.md, sezione UDP.
// Si compila con build.ps1 (compilatore C# 5 incluso in Windows, niente da installare).

using System;
using System.Collections.Generic;
using System.Diagnostics;
using System.Drawing;
using System.Globalization;
using System.IO;
using System.Net;
using System.Net.NetworkInformation;
using System.Net.Sockets;
using System.Reflection;
using System.Runtime.CompilerServices;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;
using System.Threading;
using System.Web.Script.Serialization;
using System.Windows.Forms;
using Windows.Media.Control;
using Microsoft.Win32;

[assembly: AssemblyTitle("Pebble Mouse")]
[assembly: AssemblyProduct("Pebble Mouse")]
[assembly: AssemblyCompany("TheBart91")]
[assembly: AssemblyVersion("1.2.0.0")]
[assembly: AssemblyFileVersion("1.2.0.0")]

namespace PebbleMouse
{
    static class Program
    {
        [STAThread]
        static int Main(string[] args)
        {
            // Solo per le prove: --test <impostazioni> <registro> ascolta su 127.0.0.1 e
            // scrive le azioni nel registro invece di muovere il mouse.
            if (args.Length == 3 && args[0] == "--test")
            {
                var cfg = new Settings(args[1]);
                var srv = new Server(cfg, new Actions(cfg, new LogOutput(args[2])), IPAddress.Loopback);
                srv.Track = () => new Dictionary<string, object> {
                    { "t", "track" }, { "st", 1 }, { "pos", 75 }, { "dur", 245 }, { "seek", 1 }, { "title", "Prova" }, { "artist", "Artista" } };
                srv.Run();
                return srv.Error == null ? 0 : 1;
            }

            bool first;
            using (new Mutex(true, "PebbleMouse-TheBart91", out first))
            {
                Application.EnableVisualStyles();
                Application.SetCompatibleTextRenderingDefault(false);
                if (!first)
                {
                    MessageBox.Show(Tr.S("Pebble Mouse è già aperto: cerca la sua icona vicino all'orologio di Windows.",
                        "Pebble Mouse is already running: look for its icon near the Windows clock."), "Pebble Mouse");
                    return 0;
                }
                bool hidden = Array.IndexOf(args, "--hidden") >= 0;
                Application.Run(new MainForm(hidden));
            }
            return 0;
        }
    }

    static class Tr
    {
        static readonly bool It = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName == "it";
        public static string S(string it, string en) { return It ? it : en; }
    }

    // ------------------------------------------------------------ impostazioni

    /// <summary>File di testo chiave=valore in %APPDATA%\PebbleMouse.</summary>
    class Settings
    {
        readonly string path;
        public volatile string Pin;
        public volatile float Sensitivity = 2f;
        public volatile bool Acceleration = true;
        public int Port = 8765;
        public bool TrayTipShown;

        public Settings(string path)
        {
            this.path = path;
            try
            {
                if (File.Exists(path))
                    foreach (string line in File.ReadAllLines(path))
                    {
                        int i = line.IndexOf('=');
                        if (i > 0) Load(line.Substring(0, i), line.Substring(i + 1));
                    }
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
            if (Pin == null) NewPin();
        }

        public static string DefaultPath
        {
            get
            {
                return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ApplicationData),
                    "PebbleMouse", "settings.txt");
            }
        }

        void Load(string key, string val)
        {
            float f; int n;
            if (key == "pin" && val.Length == 6 && int.TryParse(val, NumberStyles.None, CultureInfo.InvariantCulture, out n)) Pin = val;
            else if (key == "sensitivity" && float.TryParse(val, NumberStyles.Float, CultureInfo.InvariantCulture, out f)
                     && f >= 0.5f && f <= 6f) Sensitivity = f;
            else if (key == "acceleration") Acceleration = val != "0";
            else if (key == "port" && int.TryParse(val, out n) && n > 1023 && n < 65536) Port = n;
            else if (key == "traytip") TrayTipShown = val == "1";
        }

        public void NewPin()
        {
            uint v;
            // Si scartano i valori oltre l'ultimo multiplo di 1.000.000, così ogni PIN è ugualmente probabile.
            do v = BitConverter.ToUInt32(Rnd.Bytes(4), 0); while (v >= 4294000000u);
            Pin = (v % 1000000).ToString("D6");
            Save();
        }

        public void Save()
        {
            try
            {
                Directory.CreateDirectory(Path.GetDirectoryName(path));
                File.WriteAllLines(path, new[] {
                    "pin=" + Pin,
                    "sensitivity=" + Sensitivity.ToString(CultureInfo.InvariantCulture),
                    "acceleration=" + (Acceleration ? "1" : "0"),
                    "port=" + Port,
                    "traytip=" + (TrayTipShown ? "1" : "0"),
                });
            }
            catch (IOException) { }
            catch (UnauthorizedAccessException) { }
        }
    }

    static class Rnd
    {
        static readonly RNGCryptoServiceProvider rng = new RNGCryptoServiceProvider();
        public static byte[] Bytes(int n) { var b = new byte[n]; rng.GetBytes(b); return b; }
    }

    // ------------------------------------------------------------ rete

    /// <summary>
    /// Stesse regole di UdpServer.kt: PIN obbligatorio, blocco di un minuto dopo 5 PIN sbagliati,
    /// conferma dei comandi numerati e scarto delle ritrasmissioni.
    /// </summary>
    class Server
    {
        class Session
        {
            public IPEndPoint Addr;
            public long LastSeen;
            public readonly HashSet<int> Seen = new HashSet<int>();
            public readonly Queue<int> Order = new Queue<int>();
            public long PlayerUntil;   // player aperto sull'orologio: gli si manda il brano
        }

        class Failure { public int Count; public long Since; }

        const int SessionTimeoutMs = 10000, MaxFailures = 5, LockMs = 60000, MaxPacket = 4096;

        readonly Settings cfg;
        readonly Actions actions;
        readonly IPAddress bind;
        readonly Dictionary<string, Session> sessions = new Dictionary<string, Session>();
        readonly Dictionary<IPAddress, Failure> failures = new Dictionary<IPAddress, Failure>();
        readonly JavaScriptSerializer json = new JavaScriptSerializer { MaxJsonLength = MaxPacket };
        readonly Stopwatch clock = Stopwatch.StartNew();
        Socket socket;
        volatile bool running;
        volatile bool dropAll;
        long lastCleanup;

        const int PlayerExpiryMs = 75000, TrackPollMs = 700, TrackRepeatMs = 5000;
        volatile Session playerSession;
        Thread trackThread;
        public Func<Dictionary<string, object>> Track = NowPlaying.Get;

        public volatile string Client;   // indirizzo collegato, null se nessuno
        public volatile string Error;    // la porta non si apre

        public Server(Settings cfg, Actions actions, IPAddress bind)
        {
            this.cfg = cfg;
            this.actions = actions;
            this.bind = bind;
        }

        public void Start()
        {
            new Thread(Run) { IsBackground = true, Name = "udp", Priority = ThreadPriority.AboveNormal }.Start();
        }

        public void Stop()
        {
            running = false;
            Socket s = socket;
            if (s != null) s.Close();
        }

        /// <summary>Dopo un cambio di PIN chi era collegato deve ripresentarsi.</summary>
        public void DropSessions() { dropAll = true; }

        public void Run()
        {
            running = true;
            try
            {
                socket = new Socket(AddressFamily.InterNetwork, SocketType.Dgram, ProtocolType.Udp);
                socket.ExclusiveAddressUse = true;
                // Senza questo, un telefono che si scollega fa fallire la ricezione successiva (SIO_UDP_CONNRESET).
                socket.IOControl(-1744830452, new byte[] { 0, 0, 0, 0 }, null);
                socket.ReceiveTimeout = 1000;
                socket.Bind(new IPEndPoint(bind, cfg.Port));
            }
            catch (SocketException e)
            {
                Error = e.Message;
                return;
            }
            var buf = new byte[MaxPacket];
            while (running)
            {
                try
                {
                    EndPoint from = new IPEndPoint(IPAddress.Any, 0);
                    int n = socket.ReceiveFrom(buf, ref from);
                    Handle(buf, n, (IPEndPoint)from);
                }
                catch (SocketException) { }   // attesa scaduta o pacchetto troppo grande
                catch (ObjectDisposedException) { break; }
                Cleanup();
            }
            actions.ReleaseButton();
        }

        void Reply(IPEndPoint to, string msg)
        {
            try { socket.SendTo(Encoding.UTF8.GetBytes(msg), to); }
            catch (SocketException) { }
            catch (ObjectDisposedException) { }
        }

        /// <summary>
        /// Player aperto o chiuso sull'orologio. Finché è aperto un altro thread guarda il brano in
        /// riproduzione e lo manda quando cambia (e comunque ogni 5 secondi).
        /// </summary>
        void Player(Session s, bool on, long now)
        {
            if (!on) { if (playerSession == s) playerSession = null; return; }
            Interlocked.Exchange(ref s.PlayerUntil, now + PlayerExpiryMs);
            playerSession = s;
            if (trackThread != null && trackThread.IsAlive) return;
            trackThread = new Thread(TrackLoop) { IsBackground = true, Name = "brano" };
            trackThread.Start();
        }

        void TrackLoop()
        {
            var js = new JavaScriptSerializer();
            string last = null;
            long sent = 0;
            Session s, prev = null;
            while (running && (s = playerSession) != null)
            {
                long now = clock.ElapsedMilliseconds;
                if (now > Interlocked.Read(ref s.PlayerUntil)) { if (playerSession == s) playerSession = null; break; }
                Dictionary<string, object> t = Track();
                string id = Str(t, "st") + "|" + Str(t, "dur") + "|" + Str(t, "title") + "|" + Str(t, "artist");
                if (s != prev || id != last || now - sent >= TrackRepeatMs)
                {
                    Reply(s.Addr, js.Serialize(t));
                    prev = s;
                    last = id;
                    sent = now;
                }
                Thread.Sleep(TrackPollMs);
            }
        }

        static string Str(Dictionary<string, object> j, string key)
        {
            object v;
            return j.TryGetValue(key, out v) && v != null ? Convert.ToString(v, CultureInfo.InvariantCulture) : "";
        }

        static float Num(Dictionary<string, object> j, string key)
        {
            float f;
            return float.TryParse(Str(j, key), NumberStyles.Float, CultureInfo.InvariantCulture, out f) ? f : 0f;
        }

        void Handle(byte[] data, int len, IPEndPoint from)
        {
            Dictionary<string, object> j;
            try { j = json.DeserializeObject(Encoding.UTF8.GetString(data, 0, len)) as Dictionary<string, object>; }
            catch (ArgumentException) { return; }
            catch (InvalidOperationException) { return; }
            if (j == null) return;

            long now = clock.ElapsedMilliseconds;
            if (dropAll) { dropAll = false; sessions.Clear(); UpdateClient(); }
            string type = Str(j, "t");
            if (type == "hello") { Hello(j, from, now); return; }

            Session s;
            if (!sessions.TryGetValue(Str(j, "k"), out s) || !s.Addr.Equals(from))
            {
                Reply(from, "{\"t\":\"err\",\"msg\":\"auth\"}");
                return;
            }
            s.LastSeen = now;

            int n;
            if (int.TryParse(Str(j, "n"), NumberStyles.None, CultureInfo.InvariantCulture, out n) && n > 0)
            {
                Reply(from, "{\"t\":\"ack\",\"n\":" + n + "}");
                if (!s.Seen.Add(n)) return;   // ritrasmissione di un comando già eseguito
                s.Order.Enqueue(n);
                if (s.Order.Count > 256) s.Seen.Remove(s.Order.Dequeue());
            }

            switch (type)
            {
                case "ping": Reply(from, "{\"t\":\"pong\"}"); break;
                case "move": actions.Move(Num(j, "dx"), Num(j, "dy")); break;
                case "tap": actions.Tap(); break;
                case "long": actions.RightClick(); break;
                case "down": actions.PressButton(); break;
                case "up": actions.ReleaseButton(); break;
                case "scroll": actions.Scroll(Str(j, "dir")); break;
                case "back": actions.Back(); break;
                case "home": actions.Home(); break;
                case "recents": actions.Recents(); break;
                case "media": actions.Media(Str(j, "a")); break;
                case "player": Player(s, Str(j, "a") == "on", now); break;
                case "text": actions.Text(Str(j, "s")); break;
            }
        }

        void Hello(Dictionary<string, object> j, IPEndPoint from, long now)
        {
            Failure f;
            if (failures.TryGetValue(from.Address, out f) && now - f.Since > LockMs)
            {
                failures.Remove(from.Address);
                f = null;
            }
            if (f != null && f.Count >= MaxFailures)
            {
                Reply(from, "{\"t\":\"err\",\"msg\":\"locked\"}");
                return;
            }
            if (Str(j, "pin") != cfg.Pin)
            {
                if (f == null) failures[from.Address] = f = new Failure { Since = now };
                f.Count++;
                Reply(from, "{\"t\":\"err\",\"msg\":\"pin\"}");
                return;
            }
            failures.Remove(from.Address);
            foreach (string old in new List<string>(sessions.Keys))
                if (sessions[old].Addr.Equals(from)) sessions.Remove(old);
            string k = BitConverter.ToString(Rnd.Bytes(16)).Replace("-", "").ToLowerInvariant();
            sessions[k] = new Session { Addr = from, LastSeen = now };
            Reply(from, "{\"t\":\"ok\",\"k\":\"" + k + "\"}");
            UpdateClient();
        }

        void Cleanup()
        {
            long now = clock.ElapsedMilliseconds;
            if (now - lastCleanup < 1000) return;
            lastCleanup = now;
            bool changed = dropAll;
            if (dropAll) { dropAll = false; sessions.Clear(); }
            foreach (string k in new List<string>(sessions.Keys))
                if (now - sessions[k].LastSeen > SessionTimeoutMs) { sessions.Remove(k); changed = true; }
            if (changed) UpdateClient();
        }

        void UpdateClient()
        {
            string c = null;
            foreach (Session s in sessions.Values) c = s.Addr.Address.ToString();
            Client = c;
            Session p = playerSession;
            if (p != null && !sessions.ContainsValue(p)) playerSession = null;
            if (c == null) actions.ReleaseButton();   // collegamento perso durante un trascinamento
        }
    }

    // ------------------------------------------------------------ brano in riproduzione

    /// <summary>
    /// Titolo, artista e tempo da Windows (gli stessi del riquadro del volume; da Windows 10 1809).
    /// Se Windows non li dà, l'orologio mostra solo i controlli.
    /// </summary>
    static class NowPlaying
    {
        static readonly Dictionary<string, object> None = new Dictionary<string, object> { { "t", "track" }, { "st", 0 } };
        static bool missing;

        public static Dictionary<string, object> Get()
        {
            if (missing) return None;
            try { return Smtc.Get() ?? None; }
            catch (TypeLoadException) { missing = true; }
            catch (FileNotFoundException) { missing = true; }
            catch (Exception) { }   // il player si è appena chiuso, o non risponde
            return None;
        }

        /// <summary>Va al secondo indicato del brano (barra del tempo trascinata sull'orologio).</summary>
        public static void Seek(int sec)
        {
            if (missing) return;
            ThreadPool.QueueUserWorkItem(delegate
            {
                try { Smtc.Seek(sec); }
                catch (Exception) { }   // il player si è appena chiuso, o non risponde
            });
        }

        /// <summary>In una classe a parte: sui Windows senza questi componenti l'errore arriva qui e non all'avvio.</summary>
        static class Smtc
        {
            static GlobalSystemMediaTransportControlsSessionManager manager;

            static T Wait<T>(Windows.Foundation.IAsyncOperation<T> op)
            {
                for (int i = 0; op.Status == Windows.Foundation.AsyncStatus.Started; i++)
                {
                    if (i == 300) throw new TimeoutException();
                    Thread.Sleep(10);
                }
                return op.GetResults();
            }

            static GlobalSystemMediaTransportControlsSession Current()
            {
                if (manager == null) manager = Wait(GlobalSystemMediaTransportControlsSessionManager.RequestAsync());
                return manager.GetCurrentSession();
            }

            [MethodImpl(MethodImplOptions.NoInlining)]
            public static void Seek(int sec)
            {
                GlobalSystemMediaTransportControlsSession s = Current();
                if (s == null) return;
                var tl = s.GetTimelineProperties();
                TimeSpan t = tl.StartTime + TimeSpan.FromSeconds(Math.Max(0, sec));
                if (tl.EndTime <= tl.StartTime || !s.GetPlaybackInfo().Controls.IsPlaybackPositionEnabled) return;
                Wait(s.TryChangePlaybackPositionAsync((t > tl.EndTime ? tl.EndTime : t).Ticks));
            }

            [MethodImpl(MethodImplOptions.NoInlining)]
            public static Dictionary<string, object> Get()
            {
                GlobalSystemMediaTransportControlsSession s = Current();
                if (s == null) return null;
                var m = Wait(s.TryGetMediaPropertiesAsync());
                var tl = s.GetTimelineProperties();
                var info = s.GetPlaybackInfo();
                var st = info.PlaybackStatus;
                bool playing = st == GlobalSystemMediaTransportControlsSessionPlaybackStatus.Playing;
                double dur = Math.Max(0, (tl.EndTime - tl.StartTime).TotalSeconds), pos = (tl.Position - tl.StartTime).TotalSeconds;
                if (dur > 0)
                {
                    // Windows aggiorna la posizione ogni tanto: si aggiunge il tempo passato.
                    double since = (DateTimeOffset.Now - tl.LastUpdatedTime).TotalSeconds;
                    if (playing && since > 0 && since < 86400) pos += since;
                    pos = Math.Max(0, Math.Min(dur, pos));
                }
                else pos = -1;
                return new Dictionary<string, object> {
                    { "t", "track" }, { "st", playing ? 1 : 2 }, { "pos", (int)pos }, { "dur", (int)dur },
                    { "seek", dur > 0 && info.Controls.IsPlaybackPositionEnabled ? 1 : 0 },
                    { "title", Cut(m.Title) }, { "artist", Cut(string.IsNullOrEmpty(m.Artist) ? m.AlbumArtist : m.Artist) } };
            }

            static string Cut(string s) { s = (s ?? "").Trim(); return s.Length > 100 ? s.Substring(0, 100) : s; }
        }
    }

    // ------------------------------------------------------------ comandi

    /// <summary>Traduce i comandi dell'orologio in azioni del mouse e della tastiera.</summary>
    class Actions
    {
        const float MaxDelta = 200f;
        const int ScrollNotches = 2;

        readonly Settings cfg;
        readonly IOutput output;
        float restX, restY;       // frazioni di pixel non ancora usate
        bool pressed;
        bool afterText;           // l'ultima azione era una dettatura: la prossima va staccata con uno spazio

        public Actions(Settings cfg, IOutput output)
        {
            this.cfg = cfg;
            this.output = output;
        }

        public void Move(float dx, float dy)
        {
            if (float.IsNaN(dx) || float.IsNaN(dy)) return;
            dx = Math.Max(-MaxDelta, Math.Min(MaxDelta, dx));
            dy = Math.Max(-MaxDelta, Math.Min(MaxDelta, dy));
            float k = cfg.Sensitivity * output.Density;
            if (cfg.Acceleration)   // stessa curva dell'app Android (MouseService.accelGain)
                k *= Math.Max(0.5f, Math.Min(3f, 0.5f + (float)Math.Sqrt(dx * dx + dy * dy) / 12f));
            restX += dx * k;
            restY += dy * k;
            int px = (int)restX, py = (int)restY;
            restX -= px;
            restY -= py;
            if (px != 0 || py != 0) output.Move(px, py);
        }

        public void Tap()
        {
            if (EndDrag()) return;
            afterText = false;
            output.Button(Btn.Left, true);
            output.Button(Btn.Left, false);
        }

        public void RightClick()
        {
            if (EndDrag()) return;
            afterText = false;
            output.Button(Btn.Right, true);
            output.Button(Btn.Right, false);
        }

        public void PressButton()
        {
            if (pressed) return;
            pressed = true;
            afterText = false;
            output.Button(Btn.Left, true);
        }

        public void ReleaseButton() { EndDrag(); }

        bool EndDrag()
        {
            if (!pressed) return false;
            pressed = false;
            output.Button(Btn.Left, false);
            return true;
        }

        public void Scroll(string dir)
        {
            if (EndDrag()) return;
            if (dir == "up") output.Wheel(ScrollNotches, false);
            else if (dir == "down") output.Wheel(-ScrollNotches, false);
            else if (dir == "right") output.Wheel(ScrollNotches, true);
            else if (dir == "left") output.Wheel(-ScrollNotches, true);
        }

        public void Back()
        {
            output.Button(Btn.Back, true);
            output.Button(Btn.Back, false);
        }

        public void Home() { afterText = false; output.Keys(Native.VK_LWIN); }

        public void Recents() { afterText = false; output.Keys(Native.VK_LWIN, Native.VK_TAB); }

        /// <summary>Tasti multimediali della tastiera.</summary>
        public void Media(string a)
        {
            if (a == "play") output.Keys(0xB3);
            else if (a == "next") output.Keys(0xB0);
            else if (a == "prev") output.Keys(0xB1);
            else if (a == "vup") output.Keys(0xAF);
            else if (a == "vdown") output.Keys(0xAE);
            else if (a.StartsWith("seek:", StringComparison.Ordinal))
            {
                int sec;
                if (int.TryParse(a.Substring(5), NumberStyles.None, CultureInfo.InvariantCulture, out sec)) output.Seek(sec);
            }
        }

        public void Text(string s)
        {
            if (s.Length > 1000) s = s.Substring(0, 1000);
            // Niente "a capo" o tasti di controllo: potrebbero inviare un messaggio o premere un pulsante.
            var sb = new StringBuilder();
            foreach (char c in s) sb.Append(char.IsControl(c) ? ' ' : c);
            s = sb.ToString().Trim();
            if (s.Length == 0) return;
            output.Type(afterText ? " " + s : s);
            afterText = true;
        }
    }

    enum Btn { Left, Right, Back }

    interface IOutput
    {
        float Density { get; }
        void Move(int dx, int dy);
        void Button(Btn b, bool down);
        void Wheel(int notches, bool horizontal);
        void Keys(params ushort[] vk);
        void Type(string s);
        void Seek(int sec);
    }

    /// <summary>Per le prove: scrive le azioni in un file.</summary>
    class LogOutput : IOutput
    {
        readonly string path;
        public LogOutput(string path) { this.path = path; }
        void Log(string s) { File.AppendAllText(path, s + "\n", new UTF8Encoding(false)); }
        public float Density { get { return 1f; } }
        public void Move(int dx, int dy) { Log("move " + dx + " " + dy); }
        public void Button(Btn b, bool down) { Log((down ? "down " : "up ") + b); }
        public void Wheel(int n, bool h) { Log((h ? "hwheel " : "wheel ") + n); }
        public void Keys(params ushort[] vk) { Log("keys " + string.Join("+", vk)); }
        public void Type(string s) { Log("type [" + s + "]"); }
        public void Seek(int sec) { Log("seek " + sec); }
    }

    /// <summary>Mouse e tastiera veri, con SendInput.</summary>
    class WindowsOutput : IOutput
    {
        public float Density { get; private set; }

        public WindowsOutput(float density) { Density = density; }

        public void Seek(int sec) { NowPlaying.Seek(sec); }

        static void Send(params Native.INPUT[] inputs)
        {
            Native.SendInput((uint)inputs.Length, inputs, Marshal.SizeOf(typeof(Native.INPUT)));
        }

        static Native.INPUT Mouse(uint flags, int dx, int dy, int data)
        {
            var i = new Native.INPUT { type = 0 };
            i.u.mi = new Native.MOUSEINPUT { dx = dx, dy = dy, mouseData = data, dwFlags = flags };
            return i;
        }

        static Native.INPUT Key(ushort vk, ushort scan, uint flags)
        {
            var i = new Native.INPUT { type = 1 };
            i.u.ki = new Native.KEYBDINPUT { wVk = vk, wScan = scan, dwFlags = flags };
            return i;
        }

        /// <summary>
        /// Posizione assoluta calcolata da quella attuale: con un movimento relativo Windows
        /// aggiungerebbe la sua accelerazione alla nostra.
        /// </summary>
        public void Move(int dx, int dy)
        {
            Native.POINT p;
            if (!Native.GetCursorPos(out p)) return;
            Rectangle v = SystemInformation.VirtualScreen;
            int x = Math.Max(0, Math.Min(v.Width - 1, p.X + dx - v.X));
            int y = Math.Max(0, Math.Min(v.Height - 1, p.Y + dy - v.Y));
            // MOVE | ABSOLUTE | VIRTUALDESK; arrotondato per eccesso, così Windows ritrova lo stesso pixel.
            Send(Mouse(0x0001 | 0x8000 | 0x4000,
                (int)((x * 65536L + v.Width - 1) / v.Width),
                (int)((y * 65536L + v.Height - 1) / v.Height), 0));
        }

        public void Button(Btn b, bool down)
        {
            // Con i pulsanti del mouse scambiati (mancini) Windows inverte anche quelli simulati.
            if (b != Btn.Back && SystemInformation.MouseButtonsSwapped) b = b == Btn.Left ? Btn.Right : Btn.Left;
            if (b == Btn.Left) Send(Mouse(down ? 0x0002u : 0x0004u, 0, 0, 0));
            else if (b == Btn.Right) Send(Mouse(down ? 0x0008u : 0x0010u, 0, 0, 0));
            else Send(Mouse(down ? 0x0080u : 0x0100u, 0, 0, 1));   // XBUTTON1 = "indietro"
        }

        public void Wheel(int notches, bool horizontal)
        {
            Send(Mouse(horizontal ? 0x1000u : 0x0800u, 0, 0, notches * 120));
        }

        public void Keys(params ushort[] vk)
        {
            var list = new List<Native.INPUT>();
            foreach (ushort k in vk) list.Add(Key(k, 0, Extended(k)));
            for (int i = vk.Length - 1; i >= 0; i--) list.Add(Key(vk[i], 0, 2u | Extended(vk[i])));
            Send(list.ToArray());
        }

        // Tasto Windows e tasti multimediali (0xAE-0xB3) sono "estesi" (KEYEVENTF_EXTENDEDKEY).
        static uint Extended(ushort vk) { return vk == Native.VK_LWIN || (vk >= 0xAE && vk <= 0xB3) ? 1u : 0u; }

        public void Type(string s)
        {
            var list = new List<Native.INPUT>();
            foreach (char c in s)
            {
                list.Add(Key(0, c, 4u));        // KEYEVENTF_UNICODE
                list.Add(Key(0, c, 4u | 2u));
            }
            Send(list.ToArray());
        }
    }

    static class Native
    {
        public const ushort VK_TAB = 0x09, VK_LWIN = 0x5B;

        [StructLayout(LayoutKind.Sequential)]
        public struct POINT { public int X, Y; }

        [StructLayout(LayoutKind.Sequential)]
        public struct MOUSEINPUT { public int dx, dy, mouseData; public uint dwFlags, time; public IntPtr dwExtraInfo; }

        [StructLayout(LayoutKind.Sequential)]
        public struct KEYBDINPUT { public ushort wVk, wScan; public uint dwFlags, time; public IntPtr dwExtraInfo; }

        [StructLayout(LayoutKind.Explicit)]
        public struct UNION { [FieldOffset(0)] public MOUSEINPUT mi; [FieldOffset(0)] public KEYBDINPUT ki; }

        [StructLayout(LayoutKind.Sequential)]
        public struct INPUT { public uint type; public UNION u; }

        [DllImport("user32.dll", SetLastError = true)]
        public static extern uint SendInput(uint n, INPUT[] inputs, int size);

        [DllImport("user32.dll")]
        public static extern bool GetCursorPos(out POINT p);
    }

    // ------------------------------------------------------------ finestra

    class MainForm : Form
    {
        const string RunKey = @"Software\Microsoft\Windows\CurrentVersion\Run";
        static readonly Color Orange = Color.FromArgb(255, 85, 0);

        readonly Settings cfg = new Settings(Settings.DefaultPath);
        readonly Server server;
        readonly NotifyIcon tray;
        readonly Label status, address, pin;
        readonly System.Windows.Forms.Timer timer;
        bool allowShow, exiting;

        public MainForm(bool hidden)
        {
            allowShow = !hidden;
            float dpi;
            using (Graphics g = Graphics.FromHwnd(IntPtr.Zero)) dpi = g.DpiX / 96f;

            SuspendLayout();
            AutoScaleDimensions = new SizeF(96f, 96f);
            AutoScaleMode = AutoScaleMode.Dpi;
            Text = "Pebble Mouse";
            Icon = Icon.ExtractAssociatedIcon(Application.ExecutablePath);
            Font = new Font("Segoe UI", 10f);
            BackColor = Color.White;
            FormBorderStyle = FormBorderStyle.FixedSingle;
            MaximizeBox = false;
            StartPosition = FormStartPosition.CenterScreen;
            AutoSize = true;
            AutoSizeMode = AutoSizeMode.GrowAndShrink;

            var p = new FlowLayoutPanel {
                FlowDirection = FlowDirection.TopDown, WrapContents = false,
                AutoSize = true, AutoSizeMode = AutoSizeMode.GrowAndShrink, Padding = new Padding(20, 14, 20, 16),
            };
            Controls.Add(p);

            status = Row(p, "", 12f, FontStyle.Bold, Color.Black, 0);
            Row(p, Tr.S("Scrivi questi dati nelle impostazioni di Pebble Mouse (app Pebble sul telefono), modalità Wi-Fi:",
                "Enter these in the Pebble Mouse settings (Pebble app on the phone), Wi-Fi mode:"),
                9.5f, FontStyle.Regular, Color.DimGray, 10);
            Row(p, Tr.S("Indirizzo IP", "IP address"), 9.5f, FontStyle.Regular, Color.DimGray, 8);
            address = Row(p, "", 16f, FontStyle.Bold, Orange, 0);
            Row(p, "PIN", 9.5f, FontStyle.Regular, Color.DimGray, 6);
            pin = Row(p, cfg.Pin, 16f, FontStyle.Bold, Orange, 0);

            var newPin = new Button { Text = Tr.S("Nuovo PIN", "New PIN"), AutoSize = true, Margin = new Padding(3, 4, 3, 0) };
            newPin.Click += delegate { cfg.NewPin(); pin.Text = cfg.Pin; server.DropSessions(); };
            p.Controls.Add(newPin);

            Row(p, Tr.S("Velocità del cursore", "Cursor speed"), 9.5f, FontStyle.Regular, Color.DimGray, 14);
            var speed = new TrackBar {
                Minimum = 5, Maximum = 60, TickFrequency = 5, SmallChange = 1, LargeChange = 5, Width = 340,
                Value = (int)Math.Round(cfg.Sensitivity * 10),
            };
            speed.ValueChanged += delegate { cfg.Sensitivity = speed.Value / 10f; };
            speed.MouseUp += delegate { cfg.Save(); };
            speed.KeyUp += delegate { cfg.Save(); };
            p.Controls.Add(speed);

            var accel = new CheckBox {
                Text = Tr.S("Accelerazione (veloce = più lontano, lento = più preciso)", "Acceleration (fast = farther, slow = more precise)"),
                AutoSize = true, Checked = cfg.Acceleration,
            };
            accel.CheckedChanged += delegate { cfg.Acceleration = accel.Checked; cfg.Save(); };
            p.Controls.Add(accel);

            var auto = new CheckBox { Text = Tr.S("Avvia con Windows", "Start with Windows"), AutoSize = true, Checked = AutoStart };
            auto.CheckedChanged += delegate { AutoStart = auto.Checked; };
            p.Controls.Add(auto);

            ResumeLayout(true);

            var menu = new ContextMenuStrip();
            menu.Items.Add(Tr.S("Apri", "Open"), null, delegate { ShowWindow(); });
            menu.Items.Add(Tr.S("Esci", "Exit"), null, delegate { exiting = true; Close(); });
            tray = new NotifyIcon { Icon = Icon, Text = "Pebble Mouse", ContextMenuStrip = menu, Visible = true };
            tray.MouseClick += delegate(object s, MouseEventArgs e) { if (e.Button == MouseButtons.Left) ShowWindow(); };

            server = new Server(cfg, new Actions(cfg, new WindowsOutput(dpi)), IPAddress.Any);
            server.Start();

            timer = new System.Windows.Forms.Timer { Interval = 1000 };
            timer.Tick += delegate { RefreshStatus(); };
            timer.Start();
            RefreshStatus();
        }

        static Label Row(Control parent, string text, float size, FontStyle style, Color color, int top)
        {
            var l = new Label {
                Text = text, AutoSize = true, MaximumSize = new Size(360, 0), ForeColor = color,
                Font = new Font("Segoe UI", size, style), Margin = new Padding(3, top, 3, 0),
            };
            parent.Controls.Add(l);
            return l;
        }

        void RefreshStatus()
        {
            string client = server.Client, text;
            Color color;
            if (server.Error != null)
            {
                text = Tr.S("Porta " + cfg.Port + " non disponibile: chiudi l'altro programma che la usa e riapri Pebble Mouse",
                    "Port " + cfg.Port + " is not available: close the other program using it and reopen Pebble Mouse");
                color = Color.Firebrick;
            }
            else if (client != null) { text = Tr.S("Telefono collegato (", "Phone connected (") + client + ")"; color = Color.SeaGreen; }
            else { text = Tr.S("In attesa del telefono...", "Waiting for the phone..."); color = Color.DimGray; }
            if (status.Text != text) { status.Text = text; status.ForeColor = color; }
            if (Visible || address.Text == "")
            {
                string a = Addresses();
                if (address.Text != a) address.Text = a;
            }
        }

        /// <summary>Indirizzi Wi-Fi ed Ethernet; per primi quelli con accesso a una rete (non VPN o schede virtuali).</summary>
        static string Addresses()
        {
            var first = new List<string>();
            var others = new List<string>();
            foreach (NetworkInterface n in NetworkInterface.GetAllNetworkInterfaces())
            {
                if (n.OperationalStatus != OperationalStatus.Up) continue;
                if (n.NetworkInterfaceType != NetworkInterfaceType.Wireless80211 &&
                    n.NetworkInterfaceType != NetworkInterfaceType.Ethernet) continue;
                IPInterfaceProperties ip = n.GetIPProperties();
                bool gateway = false;
                foreach (GatewayIPAddressInformation g in ip.GatewayAddresses)
                    if (g.Address.AddressFamily == AddressFamily.InterNetwork && !g.Address.Equals(IPAddress.Any)) gateway = true;
                foreach (UnicastIPAddressInformation u in ip.UnicastAddresses)
                {
                    if (u.Address.AddressFamily != AddressFamily.InterNetwork) continue;
                    string a = u.Address.ToString();
                    if (!a.StartsWith("169.254.")) (gateway ? first : others).Add(a);
                }
            }
            if (first.Count == 0) first = others;
            return first.Count == 0 ? Tr.S("nessuna rete", "no network") : string.Join("\n", first);
        }

        static bool AutoStart
        {
            get
            {
                using (RegistryKey k = Registry.CurrentUser.OpenSubKey(RunKey))
                    return k != null && k.GetValue("PebbleMouse") != null;
            }
            set
            {
                using (RegistryKey k = Registry.CurrentUser.CreateSubKey(RunKey))
                {
                    if (value) k.SetValue("PebbleMouse", "\"" + Application.ExecutablePath + "\" --hidden");
                    else k.DeleteValue("PebbleMouse", false);
                }
            }
        }

        void ShowWindow()
        {
            allowShow = true;
            Show();
            WindowState = FormWindowState.Normal;
            Activate();
            RefreshStatus();
        }

        protected override void SetVisibleCore(bool value)
        {
            if (value && !allowShow)
            {
                if (!IsHandleCreated) CreateHandle();   // avvio nascosto: solo l'icona vicino all'orologio
                value = false;
            }
            base.SetVisibleCore(value);
        }

        protected override void OnFormClosing(FormClosingEventArgs e)
        {
            // La X nasconde la finestra: il programma resta attivo vicino all'orologio.
            if (!exiting && e.CloseReason == CloseReason.UserClosing)
            {
                e.Cancel = true;
                Hide();
                if (!cfg.TrayTipShown)
                {
                    cfg.TrayTipShown = true;
                    cfg.Save();
                    tray.ShowBalloonTip(5000, "Pebble Mouse", Tr.S("Resta attivo qui. Per chiuderlo: tasto destro, Esci.",
                        "Still running here. To close it: right click, Exit."), ToolTipIcon.Info);
                }
                return;
            }
            timer.Stop();
            tray.Visible = false;
            server.Stop();
            base.OnFormClosing(e);
        }
    }
}
