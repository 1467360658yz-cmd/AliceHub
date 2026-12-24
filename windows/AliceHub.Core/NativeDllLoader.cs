using System.Reflection;
using System.Runtime.InteropServices;

namespace AliceHub.Core;

internal static class NativeDllLoader
{
    internal const string ArchiveLibrary = "alicehub-archive";
    internal const string SyncLibrary = "alicehub-sync";
    private static int _registered;

    internal static void EnsureRegistered()
    {
        if (Interlocked.Exchange(ref _registered, 1) == 0)
            NativeLibrary.SetDllImportResolver(typeof(NativeDllLoader).Assembly, Resolve);
    }

    private static IntPtr Resolve(string name, Assembly assembly, DllImportSearchPath? searchPath)
    {
        if (!OperatingSystem.IsWindows())
            return IntPtr.Zero;

        string? dllName = name switch
        {
            ArchiveLibrary => "libarchive-13.dll",
            SyncLibrary => "alicehub_sync_transport.dll",
            _ => null,
        };
        if (dllName is null)
            return IntPtr.Zero;

        const uint flags = 0x00000100 | 0x00001000; // LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_DEFAULT_DIRS
        string enginesPath = Path.Combine(AppContext.BaseDirectory, "engines", dllName);
        IntPtr handle = LoadLibraryEx(enginesPath, IntPtr.Zero, flags);
        if (handle != IntPtr.Zero)
            return handle;

        string basePath = Path.Combine(AppContext.BaseDirectory, dllName);
        return LoadLibraryEx(basePath, IntPtr.Zero, flags);
    }

    [DllImport("kernel32.dll", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr LoadLibraryEx(string path, IntPtr file, uint flags);
}
