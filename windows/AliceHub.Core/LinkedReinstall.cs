using System.Security.Cryptography;
using System.Text;

namespace AliceHub.Core;

public sealed record LinkedReinstall(string ExternalPath, string Consent)
{
    public static LinkedReinstall? Inspect(string libraryPath)
    {
        if (!GameLibrary.IsReparsePoint(libraryPath))
            return null;

        FileSystemInfo target = new DirectoryInfo(libraryPath).ResolveLinkTarget(returnFinalTarget: true)
            ?? throw new IOException("Could not resolve the existing library link.");
        string externalPath = GameInstanceIdentity.NormalizePath(target.FullName);
        string binding = GameInstanceIdentity.NormalizePath(libraryPath) + "\0" + externalPath;
        string consent = Convert.ToHexString(SHA256.HashData(Encoding.UTF8.GetBytes(binding.ToUpperInvariant())));
        return new(externalPath, consent);
    }

    internal static string GetConsent(string libraryPath) =>
        Inspect(libraryPath)?.Consent ?? throw new IOException("The existing library link changed.");
}
