import QtQuick

// Нота на фоне караоке: падает и лопается. Пять видов, у каждого своё движение и хлопок:
// 0 ♪ прямо вниз → пузырь (раздувается и тает)
// 1 ♫ покачиваясь → брызги точек во все стороны
// 2 ♩ вращаясь → расходящееся кольцо
// 3 ♬ прыжками → сплющивается о «пол»
// 4 ♯ медленно парит → сжимается в искру и вспыхивает крестиком
// Создаётся динамически и сама удаляется после хлопка.
Item {
    id: note

    property int kind: 0
    property color color: "white"
    property real fallTo: 400   // где лопнуть (y)
    property real size: 30

    readonly property var glyphs: ["♪", "♫", "♩", "♬", "♯"]
    readonly property var durations: [5200, 6400, 5600, 6000, 8200]

    width: size
    height: size
    y: -size * 1.5
    opacity: 0

    property bool popped: false

    // Смещение вбок (покачивание/парение) — у обёртки, символ внутри.
    Item {
        id: swayer
        width: note.width
        height: note.height
        Text {
            id: glyph
            anchors.centerIn: parent
            text: note.glyphs[note.kind]
            color: note.color
            font.pixelSize: note.size
        }
    }

    // ── Падение ──────────────────────────────────────────────────────────
    ParallelAnimation {
        id: fall
        NumberAnimation {
            target: note; property: "y"; to: note.fallTo
            duration: note.durations[note.kind]
            easing.type: note.kind === 3 ? Easing.OutBounce
                         : note.kind === 4 ? Easing.InOutSine : Easing.InQuad
        }
        NumberAnimation { target: note; property: "opacity"; to: 1; duration: 900 }
        onFinished: note.pop()
    }

    // Покачивание (♫) и парение (♯) — смещение самого символа.
    SequentialAnimation {
        running: note.kind === 1 || note.kind === 4
        loops: Animation.Infinite
        NumberAnimation { target: swayer; property: "x"; to: note.kind === 1 ? 22 : 10; duration: note.kind === 1 ? 900 : 1700; easing.type: Easing.InOutSine }
        NumberAnimation { target: swayer; property: "x"; to: note.kind === 1 ? -22 : -10; duration: note.kind === 1 ? 900 : 1700; easing.type: Easing.InOutSine }
    }
    // Вращение (♩), покачивание наклоном (♯).
    RotationAnimation {
        target: glyph; running: note.kind === 2 && !note.popped
        from: 0; to: 360; duration: 2600; loops: Animation.Infinite
    }
    SequentialAnimation {
        running: note.kind === 4 && !note.popped
        loops: Animation.Infinite
        NumberAnimation { target: glyph; property: "rotation"; to: 14; duration: 1700; easing.type: Easing.InOutSine }
        NumberAnimation { target: glyph; property: "rotation"; to: -14; duration: 1700; easing.type: Easing.InOutSine }
    }

    // ── Хлопок ───────────────────────────────────────────────────────────
    function pop() {
        popped = true
        switch (kind) {
        case 0: popBubble.start(); break
        case 1: popSplash.start(); break
        case 2: popRing.start(); break
        case 3: popSquash.start(); break
        default: popSpark.start(); break
        }
    }

    // ♪ пузырь
    ParallelAnimation {
        id: popBubble
        NumberAnimation { target: glyph; property: "scale"; to: 2.1; duration: 380; easing.type: Easing.OutCubic }
        NumberAnimation { target: note; property: "opacity"; to: 0; duration: 380 }
        onFinished: note.destroy()
    }

    // ♫ брызги
    Repeater {
        id: drops
        model: note.kind === 1 ? 7 : 0
        Rectangle {
            required property int index
            readonly property real angle: index / 7 * Math.PI * 2 + 0.3
            property real dist: 0
            x: note.width / 2 - width / 2 + Math.cos(angle) * dist + swayer.x
            y: note.height / 2 - height / 2 + Math.sin(angle) * dist
            width: 4; height: 4; radius: 2
            color: note.color
            visible: note.popped
        }
    }
    ParallelAnimation {
        id: popSplash
        NumberAnimation { target: glyph; property: "opacity"; to: 0; duration: 120 }
        ScriptAction {
            script: {
                for (let i = 0; i < drops.count; ++i)
                    splashAnim.createObject(note, { target: drops.itemAt(i) }).start()
            }
        }
        PauseAnimation { duration: 520 }
        NumberAnimation { target: note; property: "opacity"; to: 0; duration: 260 }
        onFinished: note.destroy()
    }
    Component {
        id: splashAnim
        NumberAnimation { property: "dist"; to: 26 + Math.random() * 14; duration: 520; easing.type: Easing.OutCubic }
    }

    // ♩ кольцо
    Rectangle {
        id: ring
        anchors.centerIn: parent
        width: note.size * 0.6; height: width; radius: width / 2
        color: "transparent"
        border.color: note.color
        border.width: 1.5
        visible: note.popped && note.kind === 2
    }
    ParallelAnimation {
        id: popRing
        NumberAnimation { target: glyph; property: "scale"; to: 0.2; duration: 220; easing.type: Easing.InCubic }
        NumberAnimation { target: glyph; property: "opacity"; to: 0; duration: 220 }
        NumberAnimation { target: ring; property: "width"; to: note.size * 2.6; duration: 650; easing.type: Easing.OutCubic }
        NumberAnimation { target: ring; property: "opacity"; from: 1; to: 0; duration: 650 }
        onFinished: note.destroy()
    }

    // ♬ сплющивание
    SequentialAnimation {
        id: popSquash
        ParallelAnimation {
            NumberAnimation { target: glyphScale; property: "yScale"; to: 0.25; duration: 160; easing.type: Easing.OutQuad }
            NumberAnimation { target: glyphScale; property: "xScale"; to: 1.7; duration: 160; easing.type: Easing.OutQuad }
        }
        NumberAnimation { target: note; property: "opacity"; to: 0; duration: 360 }
        ScriptAction { script: note.destroy() }
    }
    Scale { id: glyphScale; origin.x: glyph.width / 2; origin.y: glyph.height }
    Component.onCompleted: {
        if (kind === 3)
            glyph.transform = glyphScale
        fall.start()
    }

    // ♯ искра
    Text {
        id: spark
        x: swayer.x + (note.width - width) / 2
        y: (note.height - height) / 2
        text: "+"
        color: note.color
        font.pixelSize: note.size * 0.7
        opacity: 0
        scale: 0.2
    }
    SequentialAnimation {
        id: popSpark
        NumberAnimation { target: glyph; property: "scale"; to: 0.05; duration: 300; easing.type: Easing.InBack }
        ParallelAnimation {
            NumberAnimation { target: spark; property: "opacity"; from: 1; to: 0; duration: 520 }
            NumberAnimation { target: spark; property: "scale"; to: 1.6; duration: 520; easing.type: Easing.OutCubic }
            NumberAnimation { target: spark; property: "rotation"; to: 90; duration: 520 }
        }
        ScriptAction { script: note.destroy() }
    }
}
