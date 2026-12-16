using System.Runtime.InteropServices;

namespace AliceHub.Core;

internal static class FileSystemLinks
{
    private const uint DeleteAccess = 0x00010000;
    private const uint FileShareAll = 0x00000001 | 0x00000002 | 0x00000004;
    private const uint OpenExisting = 3;
    private const uint FileFlagOpenReparsePoint = 0x00200000;

    /// <summary>
    /// Attempts to create a same-volume hard link at <paramref name="linkPath"/> pointing to
    /// <paramref name="existingFilePath"/>. Returns false when unsupported, cross-volume,
    /// read-only, a reparse point, or when the existing file is locked against deletion on Windows.
    /// </summary>
    public static bool TryCreateHardLink(string linkPath, string existingFilePath)
    {
        if (string.IsNullOrWhiteSpace(linkPath) || string.IsNullOrWhiteSpace(existingFilePath))
            return false;

        try
        {
            FileAttributes attrs = File.GetAttributes(existingFilePath);
            if ((attrs & (FileAttributes.Directory | FileAttributes.ReparsePoint | FileAttributes.ReadOnly)) != 0)
                return false;

            if (OperatingSystem.IsWindows())
            {
                // Verify no handle holds existingFilePath without FILE_SHARE_DELETE, otherwise
                // unlinking a backup hard link during rollback would fail with ERROR_SHARING_VIOLATION.
                if (!CanRequestDeleteAccess(existingFilePath))
                    return false;
                return CreateHardLinkW(linkPath, existingFilePath, IntPtr.Zero);
            }

            if (OperatingSystem.IsLinux() || OperatingSystem.IsMacOS())
                return PosixLink(existingFilePath, linkPath) == 0;

            return false;
        }
        catch
        {
            return false;
        }
    }

    private static bool CanRequestDeleteAccess(string path)
    {
        IntPtr handle = CreateFileW(path, DeleteAccess, FileShareAll, IntPtr.Zero, OpenExisting, FileFlagOpenReparsePoint, IntPtr.Zero);
        if (handle == IntPtr.Zero || handle == new IntPtr(-1))
            return false;
        CloseHandle(handle);
        return true;
    }

    [DllImport("kernel32.dll", EntryPoint = "CreateHardLinkW", CharSet = CharSet.Unicode, SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CreateHardLinkW(string lpFileName, string lpExistingFileName, IntPtr lpSecurityAttributes);

    [DllImport("kernel32.dll", EntryPoint = "CreateFileW", CharSet = CharSet.Unicode, SetLastError = true)]
    private static extern IntPtr CreateFileW(
        string lpFileName,
        uint dwDesiredAccess,
        uint dwShareMode,
        IntPtr lpSecurityAttributes,
        uint dwCreationDisposition,
        uint dwFlagsAndAttributes,
        IntPtr hTemplateFile);

    [DllImport("kernel32.dll", SetLastError = true)]
    [return: MarshalAs(UnmanagedType.Bool)]
    private static extern bool CloseHandle(IntPtr hObject);

    [DllImport("libc", EntryPoint = "link", SetLastError = true)]
    private static extern int PosixLink(
        [MarshalAs(UnmanagedType.LPUTF8Str)] string oldPath,
        [MarshalAs(UnmanagedType.LPUTF8Str)] string newPath);
}
