using System;
using System.Collections.Generic;
using System.ComponentModel;
using System.Diagnostics;
using System.IO;
using System.Reflection;
using System.Runtime.InteropServices;
using System.Security.AccessControl;
using System.Security.Cryptography;
using System.Security.Principal;
using System.Text;
using System.Windows.Forms;
using Microsoft.Win32;
using Microsoft.Win32.SafeHandles;

[assembly: DefaultDllImportSearchPaths(DllImportSearchPath.System32)]

internal static class Setup
{
    private const string Title = "Fluidly-OBS Setup";
    private const string Receipt = ".fluidly-obs-install";
    private const string ReceiptHeader = "Fluidly-OBS installer 1";
    private const string PendingName = ".fluidly-obs-transaction";
    private const string CommittedName = ".fluidly-obs-committed";
    private const string JournalHeader = "Fluidly-OBS transaction 1";
    private static readonly string[] Payload = { "fluidly-obs.dll", "Fluidly-OBS.html", "LICENSE", "NOTICE.md" };
    private static readonly Assembly Package = Assembly.GetExecutingAssembly();
    private static readonly Version PackageVersion = Package.GetName().Version;

    private enum Action { Choose, Install, Remove }
    private enum Exit { Success, Failure, Usage, Unsupported, Busy, Conflict, Permission, Cancelled }

    private sealed class SetupError : Exception
    {
        public readonly Exit Code;
        public SetupError(Exit code, string message) : base(message) { Code = code; }
    }

    private sealed class DestinationDenied : Exception
    {
        public DestinationDenied(Win32Exception error) : base(error.Message, error) { }
    }

    private sealed class Options
    {
        public bool Silent;
        public string ObsRoot;
        public string PortableRoot;
        public Action Action;

        public static Options Parse(string[] args)
        {
            var options = new Options();
            for (int i = 0; i < args.Length; ++i)
            {
                switch (args[i])
                {
                    case "--silent":
                        if (options.Silent) throw Usage();
                        options.Silent = true;
                        break;
                    case "--install":
                    case "--uninstall":
                        if (options.Action != Action.Choose) throw Usage();
                        options.Action = args[i] == "--install" ? Action.Install : Action.Remove;
                        break;
                    case "--obs-root":
                    case "--portable":
                        string flag = args[i];
                        if (options.ObsRoot != null || options.PortableRoot != null || ++i == args.Length ||
                            String.IsNullOrWhiteSpace(args[i]) || args[i].StartsWith("--", StringComparison.Ordinal))
                            throw Usage();
                        if (flag == "--portable") options.PortableRoot = args[i];
                        else options.ObsRoot = args[i];
                        break;
                    default: throw Usage();
                }
            }
            if (options.Silent && options.Action == Action.Choose) options.Action = Action.Install;
            return options;
        }
    }

    [STAThread]
    private static int Main(string[] args)
    {
        // Respect --silent even when another argument is invalid.
        bool silent = Array.IndexOf(args, "--silent") >= 0;
        try
        {
            Options options = Options.Parse(args);
            CheckPlatform();
            bool portable = options.PortableRoot != null;
            bool admin = IsAdministrator();
            if (portable && admin)
                throw new SetupError(Exit.Permission, "Run portable setup without administrator privileges.");

            int major;
            string obsRoot = LocateObs(options, out major);
            var layout = new Layout(portable, obsRoot, major == 0 ? 33 : major);
            var alternate = new Layout(portable, obsRoot, layout.ObsMajor == 32 ? 33 : 32);
            Action action = options.Action;
            if (action == Action.Choose)
            {
                Layout existing;
                bool installed, interrupted;
                using (var pins = layout.PinDirectories())
                using (var journal = Journal.Open(layout, alternate, pins, false))
                {
                    interrupted = journal != null;
                    existing = interrupted ? layout : FindExistingLayout(layout, alternate, pins);
                    if (interrupted) installed = true; // Offer both actions; ownership is checked after recovery.
                    else using (var previous = Previous.Open(existing, pins, false)) installed = previous.Installed;
                }
                action = Choose(existing, installed, major, interrupted);
                if (action == Action.Choose) return (int)Exit.Cancelled;
            }

            string result;
            try { result = Apply(layout, alternate, obsRoot, major, action); }
            catch (DestinationDenied)
            {
                if (portable || admin || options.Silent) throw;
                // Elevation is only for an authorized standard action that needs destination access.
                // The child repeats validation and derives the standard destination itself.
                return Elevate(options, obsRoot, action);
            }
            if (!silent) MessageBox.Show(result, Title, MessageBoxButtons.OK, MessageBoxIcon.Information);
            return (int)Exit.Success;
        }
        catch (Exception error)
        {
            if (!silent) MessageBox.Show(error.Message, Title, MessageBoxButtons.OK, MessageBoxIcon.Error);
            var setup = error as SetupError;
            if (setup != null) return (int)setup.Code;
            if (error is DestinationDenied || error is UnauthorizedAccessException) return (int)Exit.Permission;
            var native = error as Win32Exception;
            if (native != null)
            {
                switch (native.NativeErrorCode)
                {
                    case 32: case 33: return (int)Exit.Busy;
                    case 5: case 1307: case 1314: return (int)Exit.Permission;
                    case 1223: return (int)Exit.Cancelled;
                }
            }
            return (int)Exit.Failure;
        }
    }

    private static SetupError Usage()
    {
        return new SetupError(Exit.Usage, "Usage: Setup.exe [--install | --uninstall] [--silent] [--obs-root PATH | --portable PATH]");
    }

    private static bool IsAdministrator()
    {
        using (WindowsIdentity identity = WindowsIdentity.GetCurrent())
            return new WindowsPrincipal(identity).IsInRole(WindowsBuiltInRole.Administrator);
    }

    private static void CheckPlatform()
    {
        var version = new Native.OsVersion { Size = Marshal.SizeOf(typeof(Native.OsVersion)) };
        ushort process, machine;
        if (Native.RtlGetVersion(ref version) != 0 || version.Major != 10 || version.Build < 22000 ||
            version.ProductType != 1 || !Environment.Is64BitProcess ||
            !Native.IsWow64Process2(Native.GetCurrentProcess(), out process, out machine) ||
            machine != Native.Amd64 || process != 0)
            throw new SetupError(Exit.Unsupported, "Windows 11 x64 is required.");
    }

    private static Action Choose(Layout existing, bool installed, int major, bool interrupted)
    {
        bool needsRemoval = existing.ObsMajor != major;
        string destination = existing.LegacyPortable ? existing.DataDirectory : existing.Directory;
        using (var form = new Form())
        {
            form.Text = Title;
            form.StartPosition = FormStartPosition.CenterScreen;
            form.FormBorderStyle = FormBorderStyle.FixedDialog;
            form.MaximizeBox = false;
            form.MinimizeBox = false;
            form.AutoScaleMode = AutoScaleMode.Font;
            form.AutoSize = true;
            form.AutoSizeMode = AutoSizeMode.GrowAndShrink;
            using (var content = new TableLayoutPanel { AutoSize = true, Padding = new Padding(16), ColumnCount = 1, RowCount = 2 })
            using (var buttons = new FlowLayoutPanel { AutoSize = true, Anchor = AnchorStyles.Right })
            {
                content.Controls.Add(new Label { AutoSize = true, MaximumSize = new System.Drawing.Size(440, 0),
                    Text = "Fluidly-OBS " + PackageVersion.ToString(3) + " for OBS " + major + "\r\n\r\n" + destination +
                        (interrupted ? "\r\n\r\nSetup will recover an interrupted operation before applying your choice." :
                            needsRemoval ? "\r\n\r\n" + MigrationMessage(existing.ObsMajor, major) : "") }, 0, 0);
                if (!needsRemoval)
                {
                    var install = new Button { AutoSize = true, Text = installed ? "&Update" : "&Install", DialogResult = DialogResult.Yes };
                    buttons.Controls.Add(install);
                    form.AcceptButton = install;
                }
                if (installed) buttons.Controls.Add(new Button { AutoSize = true, Text = "&Remove", DialogResult = DialogResult.No });
                var cancel = new Button { AutoSize = true, Text = "Cancel", DialogResult = DialogResult.Cancel };
                buttons.Controls.Add(cancel);
                content.Controls.Add(buttons, 0, 1);
                form.Controls.Add(content);
                form.CancelButton = cancel;
                switch (form.ShowDialog())
                {
                    case DialogResult.Yes: return Action.Install;
                    case DialogResult.No: return Action.Remove;
                    default: return Action.Choose;
                }
            }
        }
    }

    private static int Elevate(Options options, string obsRoot, Action action)
    {
        var start = new ProcessStartInfo(Package.Location)
        {
            Verb = "runas",
            UseShellExecute = true,
            WorkingDirectory = Environment.GetFolderPath(Environment.SpecialFolder.System),
            Arguments = (action == Action.Remove ? "--uninstall" : "--install") +
                (options.Silent ? " --silent" : "") + (obsRoot == null ? "" : " --obs-root " + QuotePath(obsRoot))
        };
        string executable = LocalPath(Package.Location);
        using (var pins = new Pins(null, null))
        {
            if (!pins.Pin(Path.GetDirectoryName(executable), false))
                throw new SetupError(Exit.Permission, "Setup location changed before elevation.");
            using (var file = OpenFile(pins, executable, Native.Read, Native.ShareRead, false, false))
            {
                if (file == null) throw new SetupError(Exit.Permission, "Setup executable is missing.");
                using (Process child = Process.Start(start))
                {
                    child.WaitForExit();
                    return child.ExitCode;
                }
            }
        }
    }

    private static string QuotePath(string path)
    {
        // LocalPath rejects quotes. Double the final slash(es) before the closing quote.
        return "\"" + path + new string('\\', path.Length - path.TrimEnd('\\').Length) + "\"";
    }

    private static string LocalPath(string value)
    {
        string full;
        try
        {
            string path = value.Replace('/', '\\');
            if (path.StartsWith("\\", StringComparison.Ordinal) ||
                (path.Length >= 2 && path[1] == ':' && (path.Length < 3 || path[2] != '\\')))
                throw new ArgumentException();
            foreach (string part in path.Split('\\'))
            {
                if (part.Length == 0 || part == "." || part == "..") continue;
                if (part[part.Length - 1] == ' ' || part[part.Length - 1] == '.' || part.IndexOf('"') >= 0 ||
                    IsDeviceName(part))
                    throw new ArgumentException();
            }
            full = Path.GetFullPath(path);
            if (full.Length < 3 || full[1] != ':' || full[2] != '\\' ||
                full.IndexOf(':', 2) >= 0 || full.IndexOf('"') >= 0)
                throw new ArgumentException();
            DriveType drive = new DriveInfo(full.Substring(0, 3)).DriveType;
            if (drive != DriveType.Fixed && drive != DriveType.Removable) throw new ArgumentException();
        }
        catch (Exception e)
        {
            if (!(e is ArgumentException || e is IOException || e is NotSupportedException)) throw;
            throw new SetupError(Exit.Unsupported, "Use a local OBS folder: " + value);
        }
        return full.Length == 3 ? full : full.TrimEnd('\\');
    }

    private static bool IsDeviceName(string part)
    {
        int dot = part.IndexOf('.');
        string name = (dot < 0 ? part : part.Substring(0, dot)).TrimEnd(' ').ToUpperInvariant();
        switch (name)
        {
            case "CON": case "PRN": case "AUX": case "NUL": case "CONIN$": case "CONOUT$": return true;
            default:
                return name.Length == 4 && (name.StartsWith("COM", StringComparison.Ordinal) || name.StartsWith("LPT", StringComparison.Ordinal)) &&
                    "123456789\u00b9\u00b2\u00b3".IndexOf(name[3]) >= 0;
        }
    }

    private static IEnumerable<string> ObsCandidates()
    {
        foreach (RegistryHive hive in new[] { RegistryHive.LocalMachine, RegistryHive.CurrentUser })
        {
            foreach (RegistryView view in new[] { RegistryView.Registry64, RegistryView.Registry32 })
            {
                using (var root = RegistryKey.OpenBaseKey(hive, view))
                using (var obs = root.OpenSubKey(@"SOFTWARE\OBS Studio"))
                using (var uninstall = root.OpenSubKey(@"SOFTWARE\Microsoft\Windows\CurrentVersion\Uninstall\OBS Studio"))
                {
                    if (obs != null) yield return obs.GetValue(null) as string;
                    if (uninstall != null) yield return uninstall.GetValue("InstallLocation") as string;
                }
            }
        }
        yield return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFiles), "obs-studio");
        yield return Path.Combine(Environment.GetFolderPath(Environment.SpecialFolder.ProgramFilesX86), "obs-studio");
    }

    private static string LocateObs(Options options, out int major)
    {
        bool portable = options.PortableRoot != null, remove = options.Action == Action.Remove;
        string requested = options.PortableRoot ?? options.ObsRoot;
        if (requested != null)
        {
            string root = LocalPath(requested);
            using (var pins = new Pins(null, null))
            using (PinObsRoot(root, portable, pins, remove))
                major = ValidateObs(root, pins, remove);
            return root;
        }
        var seen = new HashSet<string>(StringComparer.OrdinalIgnoreCase);
        foreach (string value in ObsCandidates())
        {
            if (String.IsNullOrWhiteSpace(value) || !seen.Add(value)) continue;
            try
            {
                string root = LocalPath(value);
                using (var pins = new Pins(null, null))
                using (PinObsRoot(root, false, pins, false))
                    major = ValidateObs(root, pins, false);
                return root;
            }
            catch (SetupError) { }
            catch (IOException) { }
            catch (Win32Exception) { }
            catch (UnauthorizedAccessException) { }
        }
        if (remove)
        {
            // There is exactly one standard destination; OBS discovery does not authorize it.
            major = 0;
            return null;
        }
        throw new SetupError(Exit.Unsupported, "OBS Studio 32 or 33 x64 was not found. Install OBS with Browser and Text sources, or use --obs-root PATH.");
    }

    private static string ObsExe(string root) { return Path.Combine(root, @"bin\64bit\obs64.exe"); }

    private static SafeFileHandle PinObsRoot(string root, bool portable, Pins pins, bool remove)
    {
        if (root == null) return null;
        if (!pins.Pin(root, false) && (portable || !remove)) throw UnsupportedObs(root);
        if (!portable) return null;
        var marker = OpenFile(pins, Path.Combine(root, "portable_mode.txt"), Native.Read, Native.ShareRead, false, false);
        if (marker == null)
            throw new SetupError(Exit.Unsupported, "Portable OBS requires portable_mode.txt in:\r\n" + root);
        return marker;
    }

    private static SafeFileHandle OpenObsExe(string root, Pins pins, uint share)
    {
        if (root == null) return null;
        string exe = ObsExe(root);
        return pins.Pin(Path.GetDirectoryName(exe), false) ? OpenFile(pins, exe, Native.Read, share, false, false) : null;
    }

    // Zero means only files were missing, not that an unsafe or unsupported OBS binary was accepted.
    private static int ValidateObs(string root, Pins pins, bool allowMissing)
    {
        using (var binary = OpenObsExe(root, pins, Native.ShareRead))
        {
            if (binary == null && allowMissing) return 0;
            if (binary == null || !IsX64(binary)) throw UnsupportedObs(root);
            // Read the fixed version resource; no executable or module is loaded.
            int major = FileVersionInfo.GetVersionInfo(ObsExe(root)).FileMajorPart;
            if (major != 32 && major != 33) throw UnsupportedObs(root);
            bool missing = false;
            foreach (string name in new[] { "obs-browser", "obs-text" })
            {
                string modules = major == 32 ? Path.Combine(root, @"obs-plugins\64bit") : Path.Combine(root, "core", name);
                using (var module = pins.Pin(modules, false) ?
                    OpenFile(pins, Path.Combine(modules, name + ".dll"), Native.Read, Native.ShareRead, false, false) : null)
                {
                    if (module == null && allowMissing) missing = true;
                    else if (module == null || !IsX64(module)) throw UnsupportedObs(root);
                }
            }
            return missing ? 0 : major;
        }
    }

    private static SetupError UnsupportedObs(string root)
    {
        return new SetupError(Exit.Unsupported, root == null ? "OBS was not found and there is no verified Fluidly-OBS installation to remove." :
            "Expected OBS Studio 32 or 33 x64 with Browser and Text sources at:\r\n" + root);
    }

    private static bool IsX64(SafeFileHandle file)
    {
        // The FileStream does not own the pinned handle.
        using (var stream = new FileStream(new SafeFileHandle(file.DangerousGetHandle(), false), FileAccess.Read))
        using (var reader = new BinaryReader(stream))
        {
            if (stream.Length < 64 || reader.ReadUInt16() != 0x5A4D) return false;
            stream.Position = 60;
            int pe = reader.ReadInt32();
            if (pe < 64 || pe > stream.Length - 6) return false;
            stream.Position = pe;
            return reader.ReadUInt32() == 0x4550 && reader.ReadUInt16() == Native.Amd64;
        }
    }

    private sealed class Layout
    {
        public readonly bool Portable;
        public readonly int ObsMajor;
        public readonly string Directory;
        public readonly string BinaryDirectory;
        public readonly string DataDirectory;
        public readonly string[] Files = new string[Payload.Length + 1];
        public bool LegacyPortable { get { return Portable && ObsMajor == 32; } }

        public Layout(bool portable, string obsRoot, int obsMajor)
        {
            Portable = portable;
            ObsMajor = obsMajor;
            Directory = portable ? (LegacyPortable ? obsRoot : Path.Combine(obsRoot, @"plugins\fluidly-obs")) :
                Path.Combine(LocalPath(Environment.GetFolderPath(Environment.SpecialFolder.CommonApplicationData,
                    Environment.SpecialFolderOption.DoNotVerify)), @"obs-studio\plugins\fluidly-obs");
            BinaryDirectory = obsMajor == 33 ? Directory : Path.Combine(Directory, portable ? @"obs-plugins\64bit" : @"bin\64bit");
            DataDirectory = Path.Combine(Directory, LegacyPortable ? @"data\obs-plugins\fluidly-obs" : "data");
            for (int i = 0; i < Payload.Length; ++i)
                Files[i] = Path.Combine(i == 0 ? BinaryDirectory : DataDirectory, Payload[i]);
            Files[Payload.Length] = Path.Combine(DataDirectory, Receipt);
        }

        public Pins PinDirectories() { return new Pins(Portable ? null : Path.GetDirectoryName(Directory), Portable ? null : new SecureCreation()); }
    }

    private static bool HasBinary(Pins pins, string path)
    {
        if (!pins.Pin(Path.GetDirectoryName(path), false)) return false;
        using (var file = OpenFile(pins, path, Native.Read, Native.ShareRead, true, false)) return file != null;
    }

    private static Layout FindExistingLayout(Layout current, Layout alternate, Pins pins)
    {
        // The ProgramData layouts share a data directory and receipt. The DLL identifies the layout.
        if (!current.Portable)
        {
            if (!HasBinary(pins, alternate.Files[0])) return current;
            if (HasBinary(pins, current.Files[0])) throw Conflict(alternate.Files[0]);
            return alternate;
        }

        using (var previous = Previous.Open(alternate, pins, false))
            if (!previous.Installed) return current;
        using (var previous = Previous.Open(current, pins, false))
            if (previous.Installed) throw Conflict(alternate.Files[0]);
        return alternate;
    }

    private static string MigrationMessage(int previous, int current)
    {
        return "Remove the OBS " + previous + " layout with this Setup (Remove or --uninstall), then run Setup again to install for OBS " + current + ".";
    }

    private static string Apply(Layout layout, Layout alternate, string obsRoot, int major, Action action)
    {
        using (var mutex = new System.Threading.Mutex(false, @"Global\Fluidly-OBS-Setup-AE4B6864-C4B2-4D57-8D1E-E05C37948F11"))
        {
            try
            {
                if (!mutex.WaitOne(0)) throw new SetupError(Exit.Busy, "Another Fluidly-OBS installer is running.");
            }
            catch (System.Threading.AbandonedMutexException) { /* Inspect the same journal as after any other restart. */ }
            try { return ApplyLocked(layout, alternate, obsRoot, major, action); }
            finally { mutex.ReleaseMutex(); }
        }
    }

    private static string ApplyLocked(Layout layout, Layout alternate, string obsRoot, int major, Action action)
    {
        CheckObsStopped();
        bool remove = action == Action.Remove;
        using (var obs = new Pins(null, null))
        using (PinObsRoot(obsRoot, layout.Portable, obs, remove))
        {
            if (ValidateObs(obsRoot, obs, remove) != major)
                throw new SetupError(Exit.Unsupported, "The OBS version changed. Run Setup again.");
            using (var exe = OpenObsExe(obsRoot, obs, 0))
            using (var target = layout.PinDirectories())
            {
                if (exe == null && major != 0) throw UnsupportedObs(obsRoot);
                CheckObsStopped();
                bool recovered = Recover(layout, alternate, target);
                if (!remove && !layout.Portable)
                {
                    string rootBinary = Path.Combine(obsRoot, @"obs-plugins\64bit", Payload[0]);
                    if (HasBinary(obs, rootBinary)) throw Conflict(rootBinary);
                }
                Layout existing = FindExistingLayout(layout, alternate, target);
                bool needsRemoval = existing != layout;
                if (needsRemoval && !remove)
                {
                    using (Previous.Open(existing, target, false)) { }
                    throw new SetupError(Exit.Conflict, MigrationMessage(existing.ObsMajor, layout.ObsMajor));
                }

                Previous previous;
                try { previous = Previous.Open(existing, target, true); }
                catch (DestinationDenied)
                {
                    // Do not elevate for unverified files, or just to report a downgrade.
                    using (var check = Previous.Open(existing, target, false))
                        if (!remove) RejectDowngrade(check);
                    throw;
                }

                bool started = false;
                try
                {
                    using (previous)
                    {
                        if (remove && !previous.Installed)
                        {
                            if (major == 0 && !recovered) throw UnsupportedObs(obsRoot);
                            return "Fluidly-OBS is not installed here.";
                        }
                        if (!remove)
                        {
                            RejectDowngrade(previous);
                            target.Pin(layout.BinaryDirectory, true);
                            target.Pin(layout.DataDirectory, true);
                        }
                        started = true;
                        Transaction(existing, target, previous, remove);
                    }
                }
                catch (Exception original)
                {
                    if (started)
                    {
                        try { Recover(layout, alternate, target); }
                        catch (Exception repair)
                        {
                            var setup = repair as SetupError;
                            throw new SetupError(setup == null ? Exit.Failure : setup.Code,
                                original.Message + "\r\n\r\n" + repair.Message);
                        }
                    }
                    throw;
                }
                if (!remove) return "Fluidly-OBS installed.";
                return needsRemoval && major != 0 ? "Fluidly-OBS removed. Run Setup again to install for OBS " + major + "." :
                    "Fluidly-OBS removed.";
            }
        }
    }

    private static void RejectDowngrade(Previous previous)
    {
        if (!previous.Installed) return;
        Version version = previous.Version;
        var normalized = new Version(version.Major, version.Minor, Math.Max(0, version.Build), Math.Max(0, version.Revision));
        if (normalized > PackageVersion)
            throw new SetupError(Exit.Conflict, "Fluidly-OBS " + previous.Version + " is already installed. " +
                "This Setup cannot install older version " + PackageVersion + ". Use the same or a newer Setup.");
    }

    private static void CheckObsStopped()
    {
        foreach (string name in new[] { "obs64", "obs32" })
        {
            Process[] running = Process.GetProcessesByName(name);
            foreach (Process process in running) process.Dispose();
            if (running.Length != 0) throw new SetupError(Exit.Busy, "Close all OBS Studio windows before installing or removing Fluidly-OBS.");
        }
    }

    private sealed class Previous : IDisposable
    {
        public readonly SafeFileHandle[] Files = new SafeFileHandle[Payload.Length + 1];
        public bool Installed { get { return Files[Payload.Length] != null; } }
        public Version Version;
        public string[] Hashes;

        public static Previous Open(Layout layout, Pins pins, bool modify)
        {
            var previous = new Previous();
            try
            {
                bool hasBin = pins.Pin(layout.BinaryDirectory, false);
                bool hasData = pins.Pin(layout.DataDirectory, false);
                int receipt = Payload.Length;
                uint access = Native.Read | (modify ? Native.Delete : 0);
                uint share = modify ? 0 : Native.ShareRead;
                if (hasData) previous.Files[receipt] = OpenFile(pins, layout.Files[receipt], access, share, true, modify);
                using (var sha = SHA256.Create())
                {
                    if (previous.Installed)
                    {
                        if (!layout.Portable) RequireTrusted(previous.Files[receipt], layout.Files[receipt]);
                        previous.Hashes = ReadReceipt(previous.Files[receipt], layout.Files[receipt], out previous.Version);
                        previous.Hashes[receipt] = Hash(sha, previous.Files[receipt]);
                    }
                    for (int i = 0; i < Payload.Length; ++i)
                    {
                        if (i == 0 ? hasBin : hasData)
                            previous.Files[i] = OpenFile(pins, layout.Files[i], previous.Installed ? access : Native.Read,
                                previous.Installed ? share : Native.ShareRead, true, modify && previous.Installed);
                        var file = previous.Files[i];
                        if (!previous.Installed)
                        {
                            if (file != null) throw Conflict(layout.Files[i]);
                        }
                        else
                        {
                            if (file == null) throw Conflict(layout.Files[i]);
                            if (!layout.Portable) RequireTrusted(file, layout.Files[i]);
                            if (Hash(sha, file) != previous.Hashes[i]) throw Conflict(layout.Files[i]);
                        }
                    }
                }
                return previous;
            }
            catch { previous.Dispose(); throw; }
        }

        public void Dispose()
        {
            foreach (SafeFileHandle file in Files) if (file != null) file.Dispose();
        }
    }

    private static SetupError Conflict(string path)
    {
        return new SetupError(Exit.Conflict, "Setup cannot manage these Fluidly-OBS files. Check for a manual install or changed files:\r\n" + path);
    }

    private static string ReadAscii(SafeFileHandle file, int limit, string path)
    {
        using (var stream = new FileStream(new SafeFileHandle(file.DangerousGetHandle(), false), FileAccess.Read))
        using (var reader = new BinaryReader(stream))
        {
            stream.Position = 0;
            if (stream.Length > limit) throw Conflict(path);
            return Encoding.ASCII.GetString(reader.ReadBytes((int)stream.Length));
        }
    }

    private static bool IsHex(string value, int length)
    {
        if (value.Length != length) return false;
        foreach (char c in value)
            if ((c < '0' || c > '9') && (c < 'a' || c > 'f')) return false;
        return true;
    }

    private static string[] ReadReceipt(SafeFileHandle file, string path, out Version version)
    {
        string[] lines = ReadAscii(file, 512, path).Split('\n');
        if (lines.Length != Payload.Length + 3 || lines[0] != ReceiptHeader ||
            !Version.TryParse(lines[1], out version) || lines[lines.Length - 1].Length != 0) throw Conflict(path);
        var hashes = new string[Payload.Length + 1];
        for (int i = 0; i < Payload.Length; ++i)
        {
            hashes[i] = lines[i + 2];
            if (!IsHex(hashes[i], 64)) throw Conflict(path);
        }
        return hashes;
    }

    private static string HexHash(byte[] digest)
    {
        return BitConverter.ToString(digest).Replace("-", "").ToLowerInvariant();
    }

    private static string Hash(SHA256 sha, SafeFileHandle file)
    {
        using (var stream = new FileStream(new SafeFileHandle(file.DangerousGetHandle(), false), FileAccess.Read))
        {
            stream.Position = 0;
            return HexHash(sha.ComputeHash(stream));
        }
    }

    private static string WorkPath(string adjacent, string id, string suffix)
    {
        return Path.Combine(Path.GetDirectoryName(adjacent), ".fluidly-obs-" + id + "-" + suffix);
    }

    private sealed class Stage : IDisposable
    {
        public readonly string Path;
        public readonly SafeFileHandle File;
        public Stage(string path, Pins pins)
        {
            Path = path;
            File = pins.Open(path, Native.Read | Native.Write | Native.Delete, 0, Native.CreateNew,
                Native.NonDirectory | Native.WriteThrough, pins.Creation, true);
        }

        public void Write(byte[] bytes)
        {
            using (var source = new MemoryStream(bytes, false)) Write(source);
        }

        public void Write(Stream source)
        {
            using (var stream = new FileStream(new SafeFileHandle(File.DangerousGetHandle(), false), FileAccess.Write))
            {
                source.CopyTo(stream);
                stream.Flush(true);
            }
        }

        public void Dispose() { File.Dispose(); }
    }

    private static string StagePath(Layout layout, string id, int i) { return WorkPath(layout.Files[i], id, i + ".tmp"); }
    private static string BackupPath(Layout layout, string id, int i) { return WorkPath(layout.Files[i], id, i + ".bak"); }

    private sealed class Journal : IDisposable
    {
        private readonly Layout layout;
        private readonly SafeFileHandle file;
        private readonly string path, id;
        private readonly bool committed;
        private readonly string[] before, after;

        private Journal(Layout layout, SafeFileHandle file, string path, bool committed, string id, string[] before, string[] after)
        {
            this.layout = layout;
            this.file = file;
            this.path = path;
            this.committed = committed;
            this.id = id;
            this.before = before;
            this.after = after;
        }

        public static byte[] Contents(SHA256 sha, Layout layout, string id, string[] before, string[] after)
        {
            string body = JournalHeader + "\n" + id + "\n" + layout.ObsMajor + "\n" +
                (before == null ? "-" : String.Join(" ", before)) + "\n" +
                (after == null ? "-" : String.Join(" ", after)) + "\n";
            return Encoding.ASCII.GetBytes(body + HexHash(sha.ComputeHash(Encoding.ASCII.GetBytes(body))) + "\n");
        }

        private static string[] ParseHashes(string line, string path)
        {
            if (line == "-") return null;
            string[] hashes = line.Split(' ');
            if (hashes.Length != Payload.Length + 1) throw Conflict(path);
            foreach (string hash in hashes) if (!IsHex(hash, 64)) throw Conflict(path);
            return hashes;
        }

        public static Journal Open(Layout layout, Layout alternate, Pins pins, bool modify)
        {
            Journal found = null;
            try
            {
                foreach (Layout location in layout.Portable ? new[] { layout, alternate } : new[] { layout })
                {
                    if (!pins.Pin(location.DataDirectory, false)) continue;
                    foreach (string name in new[] { PendingName, CommittedName })
                    {
                        string path = Path.Combine(location.DataDirectory, name);
                        SafeFileHandle file = OpenManaged(location, pins, path, modify);
                        if (file == null) continue;
                        try
                        {
                            if (found != null) throw Conflict(path);
                            string[] lines = ReadAscii(file, 1024, path).Split('\n');
                            if (lines.Length != 7 || lines[0] != JournalHeader || !IsHex(lines[1], 32) || lines[6] != "")
                                throw Conflict(path);
                            Layout selected = lines[2] == layout.ObsMajor.ToString() ? layout :
                                lines[2] == alternate.ObsMajor.ToString() ? alternate : null;
                            if (selected == null || location.DataDirectory != selected.DataDirectory) throw Conflict(path);
                            byte[] body = Encoding.ASCII.GetBytes(String.Join("\n", lines, 0, 5) + "\n");
                            using (var sha = SHA256.Create())
                                if (HexHash(sha.ComputeHash(body)) != lines[5]) throw Conflict(path);
                            string[] before = ParseHashes(lines[3], path), after = ParseHashes(lines[4], path);
                            if (before == null && after == null) throw Conflict(path);
                            found = new Journal(selected, file, path, name == CommittedName, lines[1], before, after);
                            file = null;
                        }
                        finally { if (file != null) file.Dispose(); }
                    }
                }
                return found;
            }
            catch { if (found != null) found.Dispose(); throw; }
        }

        private static SafeFileHandle OpenManaged(Layout layout, Pins pins, string path, bool modify)
        {
            SafeFileHandle result = OpenFile(pins, path, Native.Read | (modify ? Native.Delete : 0),
                modify ? 0 : Native.ShareRead, true, modify);
            try
            {
                if (result != null && !layout.Portable) RequireTrusted(result, path);
                return result;
            }
            catch { if (result != null) result.Dispose(); throw; }
        }

        private string OpenRecovery(Pins pins, SHA256 sha, string path, bool modify, out SafeFileHandle handle)
        {
            handle = OpenManaged(layout, pins, path, modify);
            return handle == null ? null : Hash(sha, handle);
        }

        private static string Expected(string[] hashes, int i) { return hashes == null ? null : hashes[i]; }

        private static void VerifyReceipt(SafeFileHandle file, string path, string[] expected)
        {
            if (file == null) return;
            Version ignored;
            string[] hashes = ReadReceipt(file, path, out ignored);
            for (int i = 0; i < Payload.Length; ++i)
                if (hashes[i] != expected[i]) throw Conflict(path);
        }

        public void Resolve(Pins pins, bool modify)
        {
            bool hasBin = pins.Pin(layout.BinaryDirectory, false);
            int count = layout.Files.Length;
            var live = new SafeFileHandle[count];
            var backup = new SafeFileHandle[count];
            var stage = new SafeFileHandle[count];
            var discardLive = new bool[count];
            try
            {
                using (var sha = SHA256.Create())
                {
                    // Pin every candidate and validate all hashes before changing any path.
                    for (int i = 0; i < count; ++i)
                    {
                        string old = Expected(before, i), next = Expected(after, i);
                        string current = null, saved = null, staged = null;
                        string livePath = layout.Files[i], backupPath = BackupPath(layout, id, i), stagePath = StagePath(layout, id, i);
                        if (i != 0 || hasBin)
                        {
                            current = OpenRecovery(pins, sha, livePath, modify, out live[i]);
                            saved = OpenRecovery(pins, sha, backupPath, modify, out backup[i]);
                            staged = OpenRecovery(pins, sha, stagePath, modify, out stage[i]);
                        }

                        if (saved != null && saved != old) throw Conflict(backupPath);
                        if (staged != null && (committed || staged != next)) throw Conflict(stagePath);
                        // Pending backups are only consumed by rollback, which restores them to the live name.
                        bool oldInPlace = !committed && saved == null && old != null;
                        bool expectedLive = committed ? current == next : oldInPlace ? current == old : current == null || current == next;
                        if (!expectedLive) throw Conflict(livePath);
                        discardLive[i] = !committed && !oldInPlace && current != null;
                        if (discardLive[i] && staged != null) throw Conflict(stagePath);

                        if (i == Payload.Length)
                        {
                            VerifyReceipt(live[i], livePath, oldInPlace ? before : after);
                            VerifyReceipt(backup[i], backupPath, before);
                            VerifyReceipt(stage[i], stagePath, after);
                        }
                    }
                }
                if (!modify) return;

                CheckObsStopped();
                for (int i = 0; i < count; ++i)
                {
                    if (discardLive[i]) DeleteAndClose(live[i], layout.Files[i]);
                    if (stage[i] != null) DeleteAndClose(stage[i], StagePath(layout, id, i));
                    if (committed && backup[i] != null) DeleteAndClose(backup[i], BackupPath(layout, id, i));
                }
                if (!committed)
                {
                    // Restore the loadable binary last. A second interruption can repeat this preflight.
                    for (int i = 1; i < count; ++i)
                        if (backup[i] != null) Native.Rename(backup[i], layout.Files[i]);
                    if (backup[0] != null) Native.Rename(backup[0], layout.Files[0]);
                }
                Native.DeleteFile(file, path);
            }
            finally
            {
                foreach (SafeFileHandle handle in stage) if (handle != null) handle.Dispose();
                foreach (SafeFileHandle handle in backup) if (handle != null) handle.Dispose();
                foreach (SafeFileHandle handle in live) if (handle != null) handle.Dispose();
            }
        }

        public void Dispose() { file.Dispose(); }
    }

    private static void DeleteAndClose(SafeFileHandle file, string path)
    {
        Native.DeleteFile(file, path);
        file.Dispose();
    }

    private static bool Recover(Layout layout, Layout alternate, Pins pins)
    {
        try
        {
            using (var journal = Journal.Open(layout, alternate, pins, true))
            {
                if (journal == null) return false;
                journal.Resolve(pins, true);
                return true;
            }
        }
        catch (DestinationDenied)
        {
            using (var journal = Journal.Open(layout, alternate, pins, false))
                if (journal != null) journal.Resolve(pins, false);
            throw;
        }
        catch (SetupError error)
        {
            if (error.Code != Exit.Conflict) throw;
            throw new SetupError(Exit.Conflict, "Recovery stopped because a transaction record or one of its files could not be verified. " +
                "Keep the transaction records and backups. Restore the expected files from a known-good backup before retrying.\r\n\r\n" +
                error.Message);
        }
    }

    private static void Transaction(Layout layout, Pins pins, Previous previous, bool remove)
    {
        string id = Guid.NewGuid().ToString("N");
        var stages = new Stage[layout.Files.Length];
        Stage journal = null;
        bool prepared = false;
        try
        {
            using (var sha = SHA256.Create())
            {
                string[] next = null;
                if (!remove)
                {
                    next = new string[stages.Length];
                    var receipt = new StringBuilder(ReceiptHeader).Append('\n').Append(PackageVersion).Append('\n');
                    for (int i = 0; i < Payload.Length; ++i)
                    {
                        using (Stream resource = Package.GetManifestResourceStream(Payload[i]))
                        {
                            if (resource == null) throw new InvalidDataException("Missing installer resource: " + Payload[i]);
                            stages[i] = new Stage(StagePath(layout, id, i), pins);
                            stages[i].Write(resource);
                            next[i] = Hash(sha, stages[i].File);
                            receipt.Append(next[i]).Append('\n');
                        }
                    }
                    int last = Payload.Length;
                    stages[last] = new Stage(StagePath(layout, id, last), pins);
                    stages[last].Write(Encoding.ASCII.GetBytes(receipt.ToString()));
                    next[last] = Hash(sha, stages[last].File);
                }
                journal = new Stage(WorkPath(layout.Files[Payload.Length], id, "journal.tmp"), pins);
                journal.Write(Journal.Contents(sha, layout, id, previous.Hashes, next));
            }

            CheckObsStopped();
            // No live mutation before the complete intent is published. An unpublished draft
            // has a unique name and is never used for recovery or mistaken for managed payload.
            string pending = Path.Combine(layout.DataDirectory, PendingName);
            Native.Rename(journal.File, pending);
            prepared = true;
            Native.Flush(journal.File, pending);
            if (previous.Installed)
            {
                for (int i = 0; i < layout.Files.Length; ++i)
                    Native.Rename(previous.Files[i], BackupPath(layout, id, i));
            }
            if (!remove)
            {
                for (int i = 1; i < Payload.Length; ++i) Native.Rename(stages[i].File, layout.Files[i]);
                Native.Rename(stages[0].File, layout.Files[0]);
                Native.Rename(stages[Payload.Length].File, layout.Files[Payload.Length]);
            }

            // The journal rename commits even a removal. Keep the marker until cleanup finishes.
            string committed = Path.Combine(layout.DataDirectory, CommittedName);
            Native.Rename(journal.File, committed);
            Native.Flush(journal.File, committed);
            if (previous.Installed)
                for (int i = 0; i < layout.Files.Length; ++i)
                    DeleteAndClose(previous.Files[i], BackupPath(layout, id, i));
            Native.DeleteFile(journal.File, committed);
        }
        catch
        {
            if (!prepared)
            {
                if (journal != null) Native.DeleteFile(journal.File, journal.Path);
                foreach (Stage stage in stages) if (stage != null) Native.DeleteFile(stage.File, stage.Path);
            }
            throw;
        }
        finally
        {
            if (journal != null) journal.Dispose();
            foreach (Stage stage in stages) if (stage != null) stage.Dispose();
        }
    }

    private static SafeFileHandle OpenFile(Pins pins, string path, uint access, uint share, bool managed, bool destinationWrite)
    {
        var file = pins.Open(path, access, share, Native.OpenExisting, 0, null, destinationWrite);
        if (file == null) return null;
        try
        {
            Native.FileInfo info = Native.Info(file, path);
            if ((info.Attributes & (Native.DirectoryAttribute | Native.ReparseAttribute)) != 0 ||
                (managed && (info.Links != 1 || (info.Attributes & Native.ReadOnlyAttribute) != 0)))
                throw managed ? Conflict(path) : new SetupError(Exit.Unsupported, "Not an ordinary OBS file: " + path);
            return file;
        }
        catch { file.Dispose(); throw; }
    }

    private sealed class Pins : IDisposable
    {
        private readonly Dictionary<string, SafeFileHandle> handles = new Dictionary<string, SafeFileHandle>(StringComparer.OrdinalIgnoreCase);
        private readonly string protectedDirectory;
        public readonly SecureCreation Creation;

        public Pins(string protectedDirectory, SecureCreation creation)
        {
            this.protectedDirectory = protectedDirectory;
            Creation = creation;
        }

        public SafeFileHandle Open(string path, uint access, uint share, uint disposition, uint flags,
            SecureCreation security, bool destinationWrite)
        {
            return Native.OpenRelative(handles[Path.GetDirectoryName(path)], path, access, share, disposition,
                flags, security, destinationWrite);
        }

        public bool Pin(string path, bool create)
        {
            if (handles.ContainsKey(path)) return true;
            string parent = Path.GetDirectoryName(path);
            if (!String.IsNullOrEmpty(parent) && !Pin(parent, create)) return false;
            bool protect = protectedDirectory != null && (path.Equals(protectedDirectory, StringComparison.OrdinalIgnoreCase) ||
                path.StartsWith(protectedDirectory + "\\", StringComparison.OrdinalIgnoreCase));
            // Query attributes on pinned directories without requesting enumeration rights.
            uint access = Native.ReadAttributes | (protect ? Native.ReadControl : 0);
            SafeFileHandle directory;
            // Only the local drive root is resolved absolutely. Every other lookup starts at
            // the pinned parent and fails on reparse, including under a writable ancestor.
            if (String.IsNullOrEmpty(parent))
                directory = Native.OpenDrive(path, access);
            else
                directory = Open(path, access, Native.ShareRead, create ? Native.OpenOrCreate : Native.OpenExisting,
                    create ? Native.Directory : 0, protect ? Creation : null, create);
            if (directory == null) return false;
            try
            {
                var info = Native.Info(directory, path);
                if ((info.Attributes & (Native.DirectoryAttribute | Native.ReparseAttribute)) != Native.DirectoryAttribute)
                    throw new SetupError(Exit.Conflict, "Setup will not use a link or non-directory at: " + path);
                if (protect) RequireTrusted(directory, path, path.Equals(protectedDirectory, StringComparison.OrdinalIgnoreCase));
                handles.Add(path, directory);
                return true;
            }
            catch { directory.Dispose(); throw; }
        }

        public void Dispose()
        {
            foreach (var handle in handles.Values) handle.Dispose();
            if (Creation != null) Creation.Dispose();
        }
    }

    private static bool Trusted(SecurityIdentifier sid)
    {
        return sid.IsWellKnown(WellKnownSidType.LocalSystemSid) || sid.IsWellKnown(WellKnownSidType.BuiltinAdministratorsSid) ||
            sid.Value == "S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464"; // TrustedInstaller
    }

    private static void RequireTrusted(SafeFileHandle file, string path, bool sharedPluginRoot = false)
    {
        byte[] bytes = Native.Security(file, path);
        var security = new RawSecurityDescriptor(bytes, 0);
        if (security.Owner == null || !Trusted(security.Owner) || security.DiscretionaryAcl == null) throw UnsafePermissions(path);
        // ProgramData may allow creating sibling plugins. Only accept that on the shared
        // parent; never allow deleting our directory or modifying its contents or ACL.
        const int control = 0x500D0040; // GENERIC_ALL/WRITE, WRITE_OWNER/DAC, DELETE, DELETE_CHILD
        int modify = sharedPluginRoot ? control : control | 0x116;
        foreach (GenericAce entry in security.DiscretionaryAcl)
        {
            var ace = entry as QualifiedAce;
            if (ace == null || ace.AceQualifier != AceQualifier.AccessAllowed ||
                (ace.AceFlags & AceFlags.InheritOnly) != 0) continue;
            if ((ace.AccessMask & modify) != 0 && !Trusted(ace.SecurityIdentifier))
                throw UnsafePermissions(path);
        }
    }

    private static SetupError UnsafePermissions(string path)
    {
        return new SetupError(Exit.Conflict, "The standard destination must be protected from non-administrator changes. Setup will not use:\r\n" + path);
    }

    private sealed class SecureCreation : IDisposable
    {
        public readonly IntPtr Pointer;
        private readonly GCHandle descriptorHandle;

        public SecureCreation()
        {
            // Explicit owner and protected DACL, including when the inherited ProgramData ACL allows user-created directories.
            var descriptor = new RawSecurityDescriptor("O:BAG:BAD:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;GRGX;;;BU)");
            var bytes = new byte[descriptor.BinaryLength];
            descriptor.GetBinaryForm(bytes, 0);
            descriptorHandle = GCHandle.Alloc(bytes, GCHandleType.Pinned);
            Pointer = descriptorHandle.AddrOfPinnedObject();
        }

        public void Dispose() { descriptorHandle.Free(); }
    }

    private static class Native
    {
        public const ushort Amd64 = 0x8664;
        public const uint Read = 0x80000000, Write = 0x40000000, Delete = 0x00010000, ReadControl = 0x00020000, ReadAttributes = 0x80;
        public const uint ShareRead = 1, OpenExisting = 1, CreateNew = 2, OpenOrCreate = 3;
        public const uint Directory = 1, NonDirectory = 0x40, WriteThrough = 2;
        private const uint BackupSemantics = 0x02000000, OpenReparsePoint = 0x00200000;
        public const uint ReparseAttribute = 0x400, DirectoryAttribute = 0x10, ReadOnlyAttribute = 1;

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        public struct OsVersion
        {
            public int Size, Major, Minor, Build, Platform;
            [MarshalAs(UnmanagedType.ByValTStr, SizeConst = 128)] public string ServicePack;
            public ushort ServicePackMajor, ServicePackMinor, SuiteMask;
            public byte ProductType, Reserved;
        }

        [StructLayout(LayoutKind.Sequential)]
        public struct FileInfo
        {
            public uint Attributes;
            public System.Runtime.InteropServices.ComTypes.FILETIME Created, Accessed, Written;
            public uint Volume, SizeHigh, SizeLow, Links, IndexHigh, IndexLow;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct ObjectAttributes
        {
            public int Length;
            public IntPtr Root, Name;
            public uint Flags;
            public IntPtr SecurityDescriptor, SecurityQualityOfService;
        }

        [StructLayout(LayoutKind.Sequential)]
        private struct UnicodeString { public ushort Length, Capacity; public IntPtr Buffer; }

        [StructLayout(LayoutKind.Sequential, CharSet = CharSet.Unicode)]
        private struct RenameHeader { public int Replace; public IntPtr Root; public int NameBytes; public char Name; }

        [StructLayout(LayoutKind.Sequential)]
        private struct IoStatus { public IntPtr Status, Information; }

        [DllImport("ntdll.dll")] public static extern int RtlGetVersion(ref OsVersion version);
        [DllImport("ntdll.dll")] private static extern int RtlNtStatusToDosError(int status);
        [DllImport("ntdll.dll")]
        private static extern int NtCreateFile(out SafeFileHandle file, uint access, ref ObjectAttributes attributes,
            out IoStatus io, IntPtr allocation, uint fileAttributes, uint share, uint disposition, uint options,
            IntPtr extendedAttributes, uint extendedAttributesLength);
        [DllImport("ntdll.dll")]
        private static extern int NtSetInformationFile(SafeFileHandle file, out IoStatus io, IntPtr data, int size, int kind);
        [DllImport("kernel32.dll")] public static extern IntPtr GetCurrentProcess();
        [DllImport("kernel32.dll", SetLastError = true)] public static extern bool IsWow64Process2(IntPtr process, out ushort processMachine, out ushort nativeMachine);
        [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
        private static extern SafeFileHandle CreateFile(string path, uint access, uint share, IntPtr security, uint creation, uint flags, IntPtr template);
        [DllImport("kernel32.dll", SetLastError = true)] private static extern bool GetFileInformationByHandle(SafeFileHandle file, out FileInfo info);
        [DllImport("advapi32.dll", SetLastError = true)]
        private static extern bool GetKernelObjectSecurity(SafeFileHandle file, int securityInformation, byte[] descriptor, int size, out int required);
        [DllImport("kernel32.dll", SetLastError = true)]
        private static extern bool SetFileInformationByHandle(SafeFileHandle file, int kind, ref byte data, int size);
        [DllImport("kernel32.dll", SetLastError = true)] private static extern bool FlushFileBuffers(SafeFileHandle file);

        public static SafeFileHandle OpenDrive(string path, uint access)
        {
            const uint win32OpenExisting = 3;
            var file = CreateFile(path, access, ShareRead, IntPtr.Zero, win32OpenExisting,
                BackupSemantics | OpenReparsePoint, IntPtr.Zero);
            if (!file.IsInvalid) return file;
            int error = Marshal.GetLastWin32Error();
            file.Dispose();
            throw Error(error, path, false);
        }

        public static SafeFileHandle OpenRelative(SafeFileHandle parent, string path, uint access, uint share,
            uint disposition, uint flags, SecureCreation security, bool destinationWrite)
        {
            const uint caseInsensitiveNoReparse = 0x1040;
            const uint synchronize = 0x00100000, synchronous = 0x20;
            string leaf = Path.GetFileName(path);
            int length = checked(leaf.Length * sizeof(char));
            int header = Marshal.SizeOf(typeof(UnicodeString));
            IntPtr buffer = Marshal.AllocHGlobal(header);
            IntPtr name = IntPtr.Zero;
            try
            {
                name = Marshal.StringToHGlobalUni(leaf);
                Marshal.StructureToPtr(new UnicodeString { Length = (ushort)length,
                    Capacity = (ushort)(length + sizeof(char)), Buffer = name }, buffer, false);
                var attributes = new ObjectAttributes { Length = Marshal.SizeOf(typeof(ObjectAttributes)),
                    Root = parent.DangerousGetHandle(), Name = buffer, Flags = caseInsensitiveNoReparse,
                    SecurityDescriptor = security == null ? IntPtr.Zero : security.Pointer };
                SafeFileHandle file;
                IoStatus io;
                int status = NtCreateFile(out file, access | synchronize, ref attributes, out io, IntPtr.Zero, 0,
                    share, disposition, flags | synchronous | OpenReparsePoint, IntPtr.Zero, 0);
                GC.KeepAlive(parent);
                if (status >= 0) return file;
                if (file != null) file.Dispose();
                int error = RtlNtStatusToDosError(status);
                if (error == 2 || error == 3)
                {
                    if (disposition == OpenExisting) return null;
                }
                if (status == unchecked((int)0xC000050B) || error == 267)
                    throw new SetupError(Exit.Conflict, "Setup will not use a link or non-directory at: " + path);
                throw Error(error, path, destinationWrite);
            }
            finally
            {
                Marshal.FreeHGlobal(name);
                Marshal.FreeHGlobal(buffer);
            }
        }

        public static FileInfo Info(SafeFileHandle file, string path)
        {
            FileInfo info;
            if (!GetFileInformationByHandle(file, out info)) throw Error(Marshal.GetLastWin32Error(), path, false);
            return info;
        }

        public static byte[] Security(SafeFileHandle file, string path)
        {
            const int ownerAndDacl = 5;
            int size;
            GetKernelObjectSecurity(file, ownerAndDacl, null, 0, out size);
            if (size == 0) throw Error(Marshal.GetLastWin32Error(), path, false);
            var result = new byte[size];
            if (!GetKernelObjectSecurity(file, ownerAndDacl, result, size, out size))
                throw Error(Marshal.GetLastWin32Error(), path, false);
            return result;
        }

        public static Exception Error(int code, string path, bool destinationWrite)
        {
            var native = new Win32Exception(code);
            var error = new Win32Exception(code, native.Message + "\r\n" + path);
            return destinationWrite && (code == 5 || code == 1307 || code == 1314) ? (Exception)new DestinationDenied(error) : error;
        }

        public static void Rename(SafeFileHandle file, string path)
        {
            // Native FileRenameInformation with a simple name renames within the pinned directory.
            // An absolute rename would request a conflicting write handle to that directory.
            byte[] name = Encoding.Unicode.GetBytes(Path.GetFileName(path));
            int offset = Marshal.OffsetOf(typeof(RenameHeader), "Name").ToInt32();
            int size = Math.Max(Marshal.SizeOf(typeof(RenameHeader)), offset + name.Length);
            IntPtr buffer = Marshal.AllocHGlobal(size);
            try
            {
                // Replace and Root stay zero: never overwrite an unexpected entry.
                Marshal.StructureToPtr(new RenameHeader { NameBytes = name.Length }, buffer, false);
                Marshal.Copy(name, 0, IntPtr.Add(buffer, offset), name.Length);
                IoStatus io;
                int status = NtSetInformationFile(file, out io, buffer, size, 10);
                if (status < 0) throw Error(RtlNtStatusToDosError(status), path, false);
            }
            finally { Marshal.FreeHGlobal(buffer); }
        }

        public static void Flush(SafeFileHandle file, string path)
        {
            if (!FlushFileBuffers(file)) throw Error(Marshal.GetLastWin32Error(), path, false);
        }

        public static void DeleteFile(SafeFileHandle file, string path)
        {
            byte delete = 1;
            if (!SetFileInformationByHandle(file, 4, ref delete, 1))
                throw Error(Marshal.GetLastWin32Error(), path, false);
        }
    }
}
