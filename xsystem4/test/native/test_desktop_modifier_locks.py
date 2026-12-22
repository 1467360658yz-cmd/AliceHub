"""Check the lock switches sent by the Windows and Linux desktop clients."""
import json
from pathlib import Path
import re
import unittest


ROOT = Path(__file__).resolve().parents[3]

# Associate the label a player selects with the flag tested by the engine.
LOCKS = {
    "sengokurance": {
        "SR_INF_GOLD": "无限军资金", "SR_INF_AP": "无限行动次数",
        "SR_MAX_SAT": "最大满足度", "SR_ALLY_FULL_HP": "我方兵力与技数全满",
        "SR_ONE_HIT_KILL": "敌方兵力锁定为 1", "SR_UNLIM_ACTION": "武将无限行动",
    },
    "rance01": {
        "R01_FULL_HP": "锁定我方满 HP", "R01_ONE_HIT_KILL": "敌方 1 血秒杀",
        "R01_INF_GOLD": "锁定无限所持金", "R01_DROP_100": "宝箱与卡片必掉",
        "R01_NO_DEBUFF": "免疫异常状态",
    },
    "rance02": {
        "R02_ALLY_FULL_HP_SP": "我方全员满 HP 与 SP", "R02_ONE_HIT_KILL": "敌方一击必杀",
        "R02_INF_GOLD": "锁定无限所持金", "R02_INF_ITEMS": "无限消耗品",
        "R02_NO_ENCOUNT": "禁止随机遇敌",
    },
    "rance03": {
        "R03_HP": "我方 HP 不减", "R03_NO_CD": "技能零冷却", "R03_INF_ITEMS": "无限道具",
        "R03_DROP_100": "战利品必掉", "R03_ONE_HIT_KILL": "敌方一击必杀",
    },
    "rance08": {
        "R08_ALLY_FULL_HP": "锁定我方满 HP", "R08_ONE_HIT_KILL": "敌方一击必杀",
        "R08_INF_SKILLS": "无限技能次数", "R08_MAGNUM_MAX": "魔剑满蓄力",
        "R08_INF_GOLD": "锁定无限所持金", "R08_NO_ENCOUNT": "禁止随机遇敌",
    },
    "rance09": {
        "R09_ALLY_GOD": "我方无伤满 HP", "R09_ONE_HIT_KILL": "敌方一击必杀",
        "R09_INF_ACTION": "无限行动", "R09_DROP_100": "金币必掉",
        "R09_INF_RESOURCES": "无限资源",
    },
}


class DesktopModifierLocks(unittest.TestCase):
    def test_labels_match_native_flags_and_linux_export(self):
        native = (ROOT / "xsystem4/src/modifier.c").read_text(encoding="utf-8")
        flags = {name: 1 << int(n) for name, n in re.findall(
            r"#define LOCK_(\w+)\s+\(1 << (\d+)\)", native
        )}
        catalog = json.loads((ROOT / "linux-desktop/data/modifier-catalog.json").read_text(encoding="utf-8"))
        windows = (ROOT / catalog["source"]).read_text(encoding="utf-8")
        linux = {g["id"]: g["locks"] for g in catalog["games"]}
        for game, labels in LOCKS.items():
            with self.subTest(game=game):
                block = windows.split(f'"{game}",', 1)[1].split("]", 1)[0]
                rows = re.findall(r'new\(1 << (\d+), "([^"]+)", "([^"]+)", "([^"]+)"\)', block)
                switches = [dict(bit=1 << int(n), zh=zh, en=en, ja=ja) for n, zh, en, ja in rows]
                self.assertEqual(linux[game], switches)
                self.assertEqual(len(switches), len(labels))
                self.assertEqual({row["bit"]: row["zh"] for row in switches},
                                 {flags[name]: label for name, label in labels.items()})


if __name__ == "__main__":
    unittest.main()
