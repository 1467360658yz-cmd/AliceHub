namespace AliceHub.Core;

public enum ImportFailureKind
{
    Selection,
    SourceMissing,
    UnsupportedMedia,
    NoGame,
    Zip,
    Archive,
    ArchiveReader,
    IsoTrack,
    DiscImage,
    Pc98Disk,
    Pc98Boot,
    LinkTarget,
    LinkCreation,
}

public sealed class ImportFailure(ImportFailureKind kind, string source, Exception diagnostic)
    : Exception(diagnostic.Message, diagnostic)
{
    public ImportFailureKind Kind { get; } = kind;
    public string SourceName { get; } = Path.GetFileName(Path.TrimEndingDirectorySeparator(source));
}
