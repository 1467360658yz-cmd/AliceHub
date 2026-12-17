using AliceHub.Core;
using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Automation;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using Windows.UI;

namespace AliceHub.WinUI;

internal static class InputProfileDialog
{
    private static string Language => Strings.ResolveLanguage(App.Settings.Language);
    private static string T(string zh, string en, string ja) => Strings.T(Language, zh, en, ja);
    internal static string Title => T("手柄与触控", "Controller & touch", "コントローラーとタッチ");

    internal static async Task ShowAsync(XamlRoot root, GameEntry? game = null)
    {
        var profile = InputProfiles.Load(App.DataRoot, game);
        var body = new StackPanel { Spacing = 10 };
        body.Children.Add(Note(T(
            "连接 USB 或蓝牙手柄，游戏运行中也可连接或换手柄。鼠标和键盘仍可直接使用。",
            "Connect a USB or Bluetooth controller before or during play. The mouse and keyboard still work.",
            "USB または Bluetooth のコントローラーはプレイ中にも接続できます。マウスとキーボードも使えます。")));
        body.Children.Add(Note(T(
            "触控开启后，游戏内可点按按钮、拖动摇杆，或点按键盘图标打开 Windows 屏幕键盘。布局以游戏画面为基准。",
            "With touch controls on, tap buttons, drag the stick, or tap the keyboard icon to open the Windows on-screen keyboard. The layout follows the game image.",
            "タッチ操作を有効にすると、ボタンやスティックが使えます。キーボードのアイコンで Windows のスクリーン キーボードが開きます。")));
        body.Children.Add(Note(T(
            "更改在下次启动游戏时生效。System 1–3.9 支持方向和 A/B/X/Y 目标动作。",
            "Changes apply on the next launch. System 1–3.9 accept direction and A/B/X/Y actions.",
            "変更は次回起動時に反映されます。System 1–3.9 は方向と A/B/X/Y の割り当てに対応します。")));

        var deadzone = Slider(T("死区 (%)", "Deadzone (%)", "デッドゾーン (%)"), 0, 90, profile.Deadzone);
        var sensitivity = Slider(T("灵敏度 (%)", "Sensitivity (%)", "感度 (%)"), 25, 300, profile.Sensitivity);
        body.Children.Add(deadzone);
        body.Children.Add(sensitivity);
        string[] names = [
            "↑", "↓", "←", "→", "A", "B", "X", "Y", "LB", "RB", "LT", "RT",
            T("返回", "Back", "戻る"), T("开始", "Start", "スタート"), "L3", "R3",
            T("无", "Unbound", "なし"), T("摇杆", "Stick", "スティック"),
            T("键盘", "Keyboard", "キーボード")
        ];
        var bindings = new StackPanel { Spacing = 6 };
        for (int i = 0; i < InputProfile.ButtonCount; ++i)
        {
            int slot = i;
            var picker = Picker(names[i], names[..(InputProfile.Unbound + 1)], profile.Bindings[i]);
            picker.SelectionChanged += (_, _) => profile.Bindings[slot] = picker.SelectedIndex;
            bindings.Children.Add(picker);
        }
        body.Children.Add(new Expander
        {
            Header = T("物理手柄映射", "Physical controller mapping", "コントローラーの割り当て"),
            Content = bindings, HorizontalAlignment = HorizontalAlignment.Stretch
        });

        var touch = new ToggleSwitch
        {
            Header = T("在游戏内显示触控按钮", "Show touch controls in game", "ゲーム内にタッチ操作を表示"),
            IsOn = profile.TouchEnabled
        };
        body.Children.Add(touch);
        var abxyLayout = new ToggleSwitch
        {
            Header = T("Xbox ABXY 布局（交换 A/B 与 X/Y）", "Xbox ABXY layout (swap A/B and X/Y)", "Xbox ABXY レイアウト（A/B・X/Y 入替）"),
            IsOn = profile.AbxyXboxLayout
        };
        body.Children.Add(abxyLayout);
        int EffectiveAction(int act) => !abxyLayout.IsOn ? act : act switch
        {
            4 => 5,
            5 => 4,
            6 => 7,
            7 => 6,
            _ => act
        };
        string CellLabel(int act) => EffectiveAction(act) switch
        {
            0 => "↑",
            1 => "↓",
            2 => "←",
            3 => "→",
            4 => "A",
            5 => "B",
            6 => "X",
            7 => "Y",
            8 => "LB",
            9 => "RB",
            10 => "LT",
            11 => "RT",
            12 => "Bk",
            13 => "St",
            14 => "L3",
            15 => "R3",
            16 => "—",
            17 => "◎",
            18 => "⌨",
            _ => "?"
        };
        body.Children.Add(Note(T(
            "选择一个控件，然后点按预览中的新位置；如果该位置已有控件，两者会交换。",
            "Select a control, then tap its new position in the preview. Occupied positions swap.",
            "コントロールを選んでからプレビュー上の移動先をタップします。使用中の位置は入れ替わります。")));
        var slots = Picker(T("布局控件", "Layout control", "配置するコントロール"),
            Enumerable.Range(1, InputProfile.TouchCount).Select(i => i.ToString()).ToArray(), 0);
        var action = Picker(T("控件动作", "Control action", "コントロールの動作"), names, EffectiveAction(profile.Touch[0].Action));
        body.Children.Add(new StackPanel { Orientation = Orientation.Horizontal, Spacing = 10, Children = { slots, action } });
        var preview = new Grid
        {
            Height = 180,
            Background = Brush(27, 32, 49)
        };
        for (int i = 0; i < InputProfile.Columns; ++i)
            preview.ColumnDefinitions.Add(new ColumnDefinition());
        for (int i = 0; i < InputProfile.Rows; ++i)
            preview.RowDefinitions.Add(new RowDefinition());
        body.Children.Add(preview);

        void Redraw()
        {
            preview.Children.Clear();
            for (int i = 0; i < profile.Touch.Length; ++i)
            {
                var item = profile.Touch[i];
                var marker = new Border
                {
                    Background = i == slots.SelectedIndex ? Brush(73, 91, 181) : Brush(57, 65, 91),
                    CornerRadius = new CornerRadius(4),
                    Margin = new Thickness(1),
                    IsHitTestVisible = false,
                    Child = new TextBlock
                    {
                        Text = CellLabel(item.Action),
                        FontSize = 11,
                        HorizontalAlignment = HorizontalAlignment.Center,
                        VerticalAlignment = VerticalAlignment.Center,
                        Foreground = Brush(244, 248, 255)
                    }
                };
                Grid.SetColumn(marker, item.Column);
                Grid.SetRow(marker, item.Row);
                preview.Children.Add(marker);
            }
        }

        bool syncingAction = false;
        abxyLayout.Toggled += (_, _) =>
        {
            profile.AbxyXboxLayout = abxyLayout.IsOn;
            syncingAction = true;
            action.SelectedIndex = EffectiveAction(profile.Touch[slots.SelectedIndex].Action);
            syncingAction = false;
            Redraw();
        };
        slots.SelectionChanged += (_, _) =>
        {
            syncingAction = true;
            action.SelectedIndex = EffectiveAction(profile.Touch[slots.SelectedIndex].Action);
            syncingAction = false;
            Redraw();
        };
        action.SelectionChanged += (_, _) =>
        {
            if (syncingAction || action.SelectedIndex < 0)
                return;
            int selected = slots.SelectedIndex;
            profile.Touch[selected] = profile.Touch[selected] with { Action = EffectiveAction(action.SelectedIndex) };
            Redraw();
        };
        var column = Slider(T("列", "Column", "列"), 1, InputProfile.Columns, profile.Touch[0].Column + 1);
        var row = Slider(T("行", "Row", "行"), 1, InputProfile.Rows, profile.Touch[0].Row + 1);
        bool syncing = false;
        void SyncPosition()
        {
            var selected = profile.Touch[slots.SelectedIndex];
            syncing = true;
            column.Value = selected.Column + 1;
            row.Value = selected.Row + 1;
            syncing = false;
            Redraw();
        }
        void PositionChanged()
        {
            if (!syncing)
                Move((int)column.Value - 1, (int)row.Value - 1);
        }
        void Move(int x, int y)
        {
            profile.MoveTouch(slots.SelectedIndex, x, y);
            SyncPosition();
        }
        slots.SelectionChanged += (_, _) => SyncPosition();
        column.ValueChanged += (_, _) => PositionChanged();
        row.ValueChanged += (_, _) => PositionChanged();
        preview.Tapped += (_, e) =>
        {
            var location = e.GetPosition(preview);
            Move(Math.Clamp((int)(location.X * InputProfile.Columns / preview.ActualWidth), 0, InputProfile.Columns - 1),
                Math.Clamp((int)(location.Y * InputProfile.Rows / preview.ActualHeight), 0, InputProfile.Rows - 1));
        };
        body.Children.Add(column);
        body.Children.Add(row);
        Redraw();

        var dialog = new ContentDialog
        {
            XamlRoot = root,
            Title = game is null ? Title : $"{Title} · {game.GetDisplayTitle(Strings.ResolveLanguage(App.Settings.Language))}",
            Content = new ScrollViewer { Content = body, MaxHeight = 480 },
            PrimaryButtonText = T("保存", "Save", "保存"),
            SecondaryButtonText = game is null ? T("恢复默认", "Reset defaults", "既定に戻す") :
                T("使用全局设置", "Use global profile", "全体設定を使用"),
            CloseButtonText = T("取消", "Cancel", "キャンセル")
        };
        switch (await dialog.ShowAsync())
        {
            case ContentDialogResult.Primary:
                profile.Deadzone = (int)deadzone.Value;
                profile.Sensitivity = (int)sensitivity.Value;
                profile.TouchEnabled = touch.IsOn;
                profile.AbxyXboxLayout = abxyLayout.IsOn;
                InputProfiles.Save(App.DataRoot, profile, game);
                break;
            case ContentDialogResult.Secondary:
                InputProfiles.Reset(App.DataRoot, game);
                break;
        }
    }

    private static TextBlock Note(string text) => new() { Text = text, TextWrapping = TextWrapping.Wrap };
    private static SolidColorBrush Brush(byte red, byte green, byte blue) =>
        new(Color.FromArgb(255, red, green, blue));
    private static Slider Slider(string header, int minimum, int maximum, int value) =>
        new() { Header = header, Minimum = minimum, Maximum = maximum, Value = value, StepFrequency = 1 };
    private static ComboBox Picker(string header, string[] items, int selected)
    {
        var picker = new ComboBox { Header = header, ItemsSource = items, SelectedIndex = selected };
        AutomationProperties.SetName(picker, header);
        return picker;
    }
}
