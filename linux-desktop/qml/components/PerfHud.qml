import QtQuick
import QtQuick.Controls as QQC2
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.alicehub.app

// Performance HUD fed by ALICEHUB_PERF_TELEMETRY_FILE (fps, frame times, 1% low, renderer) + frame-time sparkline.
Kirigami.AbstractCard {
    id: hud
    property var perf: ({})
    contentItem: RowLayout {
        spacing: Kirigami.Units.largeSpacing
        ColumnLayout {
            Kirigami.Heading { level: 2; text: hud.perf.fps !== undefined ? hud.perf.fps.toFixed(1) + " FPS" : "— FPS" }
            QQC2.Label { opacity: 0.75; text: I18n.tr("平均帧时间", "Avg frame", "平均フレーム") + " " + (hud.perf.avgFrameMs || 0).toFixed(2) + " ms · 1% low " + (hud.perf.lowFps || 0).toFixed(1) }
            QQC2.Label { opacity: 0.75; text: "P95 " + (hud.perf.p95FrameMs || 0).toFixed(2) + " ms · max " + (hud.perf.maxFrameMs || 0).toFixed(1) + " ms · " + (hud.perf.totalFrames || 0) + " " + I18n.tr("帧", "frames", "フレーム") }
            QQC2.Label { opacity: 0.6; text: (hud.perf.engine || "") + " · " + (hud.perf.renderer || ""); elide: Text.ElideRight; Layout.maximumWidth: Kirigami.Units.gridUnit * 16 }
        }
        Canvas {
            id: spark
            Layout.fillWidth: true
            Layout.preferredHeight: Kirigami.Units.gridUnit * 4
            property var values: hud.perf.recent || []
            onValuesChanged: requestPaint()
            onWidthChanged: requestPaint()
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                const v = values
                if (!v || v.length < 2) return
                const max = Math.max(33.4, Math.max.apply(null, v))
                ctx.strokeStyle = Kirigami.Theme.disabledTextColor
                ctx.beginPath()
                const y16 = height - height * 16.7 / max
                ctx.moveTo(0, y16); ctx.lineTo(width, y16); ctx.stroke()
                ctx.strokeStyle = Kirigami.Theme.highlightColor
                ctx.lineWidth = 2
                ctx.beginPath()
                for (let i = 0; i < v.length; ++i) {
                    const x = i * width / (v.length - 1), y = height - height * v[i] / max
                    if (i === 0) ctx.moveTo(x, y); else ctx.lineTo(x, y)
                }
                ctx.stroke()
            }
        }
    }
}
