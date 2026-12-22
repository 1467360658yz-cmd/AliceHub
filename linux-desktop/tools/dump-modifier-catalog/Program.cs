using System.Text.Json;
using System.Text.Encodings.Web;
using AliceHub.Core;
var games = ModifierGameCatalog.All.Select(g => new {
  id = g.GameId, name = g.DisplayName,
  engine = g.Engine switch { GameEngine.System4 => "system4", GameEngine.System35 => "system35", _ => "system3" },
  cheatCodes = g.SupportsCheatCodes,
  locks = g.Locks.Select(l => new { bit = l.Bit, zh = l.TitleZh, en = l.TitleEn, ja = l.TitleJa }),
  actions = g.QuickActions.Select(a => new { zh = a.TitleZh, en = a.TitleEn, ja = a.TitleJa, doneZh = a.DoneZh, doneEn = a.DoneEn, doneJa = a.DoneJa, system4 = a.System4Action, system35 = a.System35Action, highRisk = a.HighRisk }),
  resources = g.ResourceFields.Select(f => new { key = f.Key, stateKey = f.EffectiveStateKey, zh = f.LabelZh, en = f.LabelEn, ja = f.LabelJa }),
  charFields = g.CharacterFields.Select(f => new { key = f.Key, zh = f.LabelZh, en = f.LabelEn, ja = f.LabelJa }),
  charGroups = g.EffectiveCharGroups.Select(cg => new {
    listKey = cg.ListKey,
    editKey = cg.EditKey,
    indexKey = cg.IndexKey,
    scopeKey = cg.ScopeKey,
    zh = cg.LabelZh,
    en = cg.LabelEn,
    ja = cg.LabelJa,
    fields = cg.Fields.Select(f => new { key = f.Key, zh = f.LabelZh, en = f.LabelEn, ja = f.LabelJa }),
  }),
  charBoost = g.CharacterBoost,
  summary = g.SummarySpecFields.Select(f => new { key = f.Key, zh = f.LabelZh, en = f.LabelEn, ja = f.LabelJa }),
});
var opts = new JsonSerializerOptions { WriteIndented = true, Encoder = JavaScriptEncoder.UnsafeRelaxedJsonEscaping };
Console.WriteLine(JsonSerializer.Serialize(new { source = "windows/AliceHub.Core/ModifierGameCatalog.cs", games }, opts));
