namespace AliceHub.Core;

public readonly record struct SaveTargetId(string Instance, string Profile);
public readonly record struct SaveBackupId(SaveTargetId Target, string Name);
public sealed record SaveTarget(SaveTargetId Id, string Name, string Directory, bool IsSelected);
public sealed record SaveFileInfo(string RelativePath, long Size, DateTime LastModifiedUtc);
public sealed record SaveIdentification(SaveFileInfo File, SaveFileKind Kind, int? Version = null, bool? Encrypted = null);
public sealed record SaveBackup(SaveBackupId Id, DateTime CreatedUtc, long Size);

public enum SaveFileKind { Unknown, System3, System35, Gsave, Rsm, SerializeStruct, JsonDebug, EngineState }
public enum SaveConflictPolicy { Reject, Skip, Overwrite }
public enum SaveFileAction { Copy, Rename, Delete, Clear }
public enum SaveExportLayout { File, Directory, Zip }
public enum SaveExportFormat { Raw, Pc }

public abstract record SaveImportSource
{
    public sealed record Directory(string Path) : SaveImportSource;
    public sealed record Files(IReadOnlyList<string> Paths) : SaveImportSource;
    public sealed record Zip(string Path) : SaveImportSource;
}

public sealed record SaveFileChange(SaveFileAction Action, string? RelativePath = null, string? DestinationRelativePath = null);
public sealed record SaveExportRequest(SaveExportLayout Layout, SaveExportFormat Format, string Destination,
    string? RelativePath = null, bool Overwrite = false);
public sealed record SaveExportResult(int Files, int Converted, int Skipped = 0);
public sealed record SaveChangeResult(int Written, int Removed, int Skipped);

public sealed class SaveChangePlan
{
    public SaveTargetId Target { get; }
    public IReadOnlyList<string> Conflicts { get; }
    public int FilesToWrite { get; }
    public int FilesToRemove { get; }
    public string DestinationDirectory => Changes.Directory;
    public IEnumerable<string> DestinationFiles => Changes.Writes.Select(file => file.Destination);
    internal SaveManagementService Owner { get; }
    internal SaveManagementService.ChangeSet Changes { get; }

    internal SaveChangePlan(SaveManagementService owner, SaveTargetId target, SaveManagementService.ChangeSet changes)
    {
        Owner = owner;
        Target = target;
        Changes = changes;
        Conflicts = Array.AsReadOnly(changes.Conflicts);
        FilesToWrite = changes.Writes.Length;
        FilesToRemove = changes.Removals.Length;
    }
}

public interface ISaveManagementService
{
    IReadOnlyList<SaveRecoveryItem> ListUnlinkedSaves();
    Task<SaveExportResult> ExportRecoveryAsync(string location, SaveExportRequest request, CancellationToken ct);
    Task<SaveChangePlan> PlanRecoveryCopyAsync(string location, SaveTargetId target, CancellationToken ct);

    IReadOnlyList<SaveTarget> ListTargets(GameEntry instance);
    SaveTarget CreateTarget(GameEntry instance, string name);
    void SelectTarget(GameEntry instance, SaveTargetId target);
    IReadOnlyList<SaveFileInfo> ListFiles(SaveTargetId target);
    Task<SaveIdentification> IdentifyAsync(SaveTargetId target, string relativePath, CancellationToken ct);

    Task<SaveChangePlan> PlanImportAsync(SaveTargetId target, SaveImportSource source, CancellationToken ct);
    Task<SaveChangePlan> PlanRestoreAsync(SaveTargetId target, SaveBackupId backup, CancellationToken ct);
    SaveChangePlan PlanFileChange(SaveTargetId target, SaveFileChange change);
    Task<SaveChangeResult> ApplyAsync(SaveChangePlan plan, SaveConflictPolicy policy, CancellationToken ct);

    Task<SaveExportResult> ExportAsync(SaveTargetId target, SaveExportRequest request, CancellationToken ct);
    IReadOnlyList<SaveBackup> ListBackups(SaveTargetId target);
    Task<SaveBackup> CreateBackupAsync(SaveTargetId target, CancellationToken ct);
    Task DeleteBackupAsync(SaveTargetId target, SaveBackupId backup, CancellationToken ct = default);
    Task<SaveChangeResult> MigrateLegacyPcAsync(SaveTargetId target, CancellationToken ct);
}
