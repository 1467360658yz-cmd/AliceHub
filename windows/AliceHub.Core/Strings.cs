using System.Globalization;

namespace AliceHub.Core;

public static class Strings
{
    public static string ResolveLanguage(string? setting)
    {
        if (setting is "zh" or "en" or "ja")
            return setting;
        string name = CultureInfo.CurrentUICulture.TwoLetterISOLanguageName.ToLowerInvariant();
        return name switch
        {
            "zh" => "zh",
            "ja" => "ja",
            _ => "en",
        };
    }

    public static string T(string lang, string zh, string en, string ja) => lang switch
    {
        "zh" => zh,
        "ja" => ja,
        _ => en,
    };

    public static string ImportError(string lang, Exception error)
    {
        if (error is ImportFailure failure)
        {
            string file = failure.SourceName;
            return failure.Kind switch
            {
                ImportFailureKind.Selection => T(lang,
                    $"无法同时导入「{file}」和其他类型的文件。请选择一个压缩包或光盘镜像，或同一游戏的多张 PC-98 磁盘。",
                    $"Cannot import “{file}” in this selection. Select one archive or disc image, or PC-98 disks from one game.",
                    $"「{file}」をこの組み合わせではインポートできません。アーカイブか光ディスクイメージを1つ、または同じゲームの PC-98 ディスクを選択してください。"),
                ImportFailureKind.SourceMissing => T(lang,
                    $"找不到或无法访问「{file}」。", $"“{file}” is missing or inaccessible.", $"「{file}」が見つからないか、アクセスできません。"),
                ImportFailureKind.UnsupportedMedia => T(lang,
                    $"不支持「{file}」的文件格式。", $"The file format of “{file}” is not supported.", $"「{file}」のファイル形式には対応していません。"),
                ImportFailureKind.NoGame => T(lang,
                    $"在「{file}」中找不到受支持的 AliceSoft 游戏文件。", $"No supported AliceSoft game files were found in “{file}”.",
                    $"「{file}」に対応するアリスソフトのゲームファイルが見つかりません。"),
                ImportFailureKind.Zip => T(lang,
                    $"无法读取 ZIP 压缩包「{file}」，文件可能已损坏或使用了不支持的格式。", $"Cannot read ZIP archive “{file}”. It may be damaged or use an unsupported format.",
                    $"ZIP アーカイブ「{file}」を読み取れません。ファイルが破損しているか、未対応の形式です。"),
                ImportFailureKind.Archive => T(lang,
                    $"无法读取压缩包「{file}」，文件可能已损坏或使用了不支持的格式。", $"Cannot read archive “{file}”. It may be damaged or use an unsupported format.",
                    $"アーカイブ「{file}」を読み取れません。ファイルが破損しているか、未対応の形式です。"),
                ImportFailureKind.ArchiveReader => T(lang,
                    $"无法启动读取「{file}」所需的压缩包组件。请完整解压 AliceHub 的 Windows 发行包后重试。",
                    $"The archive reader needed for “{file}” is unavailable. Extract the complete AliceHub Windows distribution and try again.",
                    $"「{file}」に必要なアーカイブ読み取り機能を起動できません。Windows 版 AliceHub の配布ファイルをすべて展開してから再試行してください。"),
                ImportFailureKind.IsoTrack => T(lang,
                    $"在「{file}」中找不到受支持的 ISO 9660 数据轨道。", $"No supported ISO 9660 data track found in “{file}”.",
                    $"「{file}」に対応する ISO 9660 データトラックが見つかりません。"),
                ImportFailureKind.DiscImage => T(lang,
                    $"无法读取光盘镜像「{file}」，镜像可能已损坏或使用了不支持的格式。", $"Cannot read disc image “{file}”. It may be damaged or use an unsupported format.",
                    $"光ディスクイメージ「{file}」を読み取れません。イメージが破損しているか、未対応の形式です。"),
                ImportFailureKind.Pc98Disk => T(lang,
                    $"无法读取 PC-98 磁盘镜像「{file}」，镜像可能已损坏或不包含受支持的卷。", $"Cannot read PC-98 disk image “{file}”. It may be damaged or lack a supported volume.",
                    $"PC-98 ディスクイメージ「{file}」を読み取れません。イメージが破損しているか、対応するボリュームがありません。"),
                ImportFailureKind.Pc98Boot => T(lang,
                    $"在所选镜像（含「{file}」）中找不到有效的 AliceSoft System 1–3 启动盘。", $"No valid AliceSoft System 1–3 boot disk was found in the selected images (including “{file}”).",
                    $"選択したイメージ（「{file}」を含む）に有効なアリスソフト System 1–3 の起動ディスクが見つかりません。"),
                ImportFailureKind.LinkTarget => T(lang,
                    $"无法链接「{file}」。请选择游戏库之外且不是游戏库上级目录的有效游戏文件夹。",
                    $"Cannot link “{file}”. Select a valid game folder that is neither the library nor a parent of it.",
                    $"「{file}」をリンクできません。ゲームライブラリやその親フォルダーではない、有効なゲームフォルダーを選択してください。"),
                ImportFailureKind.LinkCreation => T(lang,
                    $"无法为「{file}」创建目录链接。请检查文件系统是否支持 NTFS 目录链接，以及写入权限。",
                    $"Could not create a directory link for “{file}”. Check NTFS junction support and write permissions.",
                    $"「{file}」のフォルダーリンクを作成できません。NTFS ジャンクションへの対応と書き込み権限を確認してください。"),
                _ => ImportErrorFallback(lang),
            };
        }

        return ImportErrorFallback(lang);
    }

    private static string ImportErrorFallback(string lang) => T(lang,
        "无法导入。请确认输入包含受支持的游戏，并检查可用空间和权限。",
        "Could not import. Make sure the selected files contain a supported game, and check free space and permissions.",
        "インポートできませんでした。選択したファイルに対応ゲームが含まれていること、空き容量と権限を確認してください。");
}
