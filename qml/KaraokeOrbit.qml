import QtQuick
import QtQuick.Effects
import QtQuick.Shapes
import QtQuick.Window
import Musictrol

// Караоке «Орбита»: на весь экран поверх всего, тёмный полупрозрачный фон.
// Слева — «дышащая» обложка в кольце (прогресс + настоящий спектр), справа —
// поднимающийся текст, текущая строка заливается по словам. На фоне падают ноты.
// Пока закрыто — ничего не считается: спектр выключен, анимации стоят.
Window {
    id: win

    property bool opened: false
    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint
    color: "transparent"
    title: "Musictrol — караоке"
    visible: false

    property color accent: Music.accentColor
    Behavior on accent { ColorAnimation { duration: 900 } }
    readonly property color accentLight: Qt.lighter(accent, 1.45)

    // ── Открытие / закрытие ──────────────────────────────────────────────
    function open(targetScreen) {
        if (targetScreen)
            screen = targetScreen
        x = screen.virtualX
        y = screen.virtualY
        width = screen.width
        height = screen.height
        hideTimer.stop()
        show()
        raise()
        requestActivate()
        WindowHelper.setupWidgetWindow(win, WindowHelper.Above)
        opened = true
        root.forceActiveFocus()
        clock.sync()
    }
    function close() {
        if (!opened)
            return
        opened = false
        hideTimer.restart()
    }
    function toggle(targetScreen) { opened ? close() : open(targetScreen) }

    Timer { id: hideTimer; interval: 420; onTriggered: win.hide() }

    // Спектр слушаем только пока караоке на экране.
    Binding { target: Spectrum; property: "active"; value: win.opened }

    // ── Плавные часы: mpv сообщает позицию рывками, а заливке нужен каждый кадр ──
    QtObject {
        id: clock
        property real base: 0
        property double baseAt: 0
        property real pos: 0
        function sync() { base = Music.player.position; baseAt = Date.now(); pos = base }
    }
    Connections {
        target: Music.player
        function onPositionChanged() { clock.sync() }
        function onPausedChanged() { clock.sync() }
    }
    FrameAnimation {
        running: win.opened && !Music.player.paused && Music.hasTrack
        onTriggered: clock.pos = clock.base + Math.min(0.6, (Date.now() - clock.baseAt) / 1000)
    }
    readonly property real progress: Music.player.duration > 0 ? Math.min(1, clock.pos / Music.player.duration) : 0

    // ── Содержимое ───────────────────────────────────────────────────────
    Item {
        id: root
        anchors.fill: parent
        focus: true
        opacity: win.opened ? 1 : 0
        Behavior on opacity { NumberAnimation { duration: 380; easing.type: Easing.OutCubic } }

        Keys.onEscapePressed: win.close()
        Keys.onSpacePressed: Music.togglePause()
        Keys.onLeftPressed: Music.player.seek(Math.max(0, Music.player.position - 5))
        Keys.onRightPressed: Music.player.seek(Music.player.position + 5)

        // Фон: тёмный, с едва заметным оттенком обложки. Клик по пустому месту — закрыть.
        Rectangle {
            anchors.fill: parent
            gradient: Gradient {
                GradientStop { position: 0.0; color: Qt.rgba(0.04, 0.03, 0.07, 0.90) }
                GradientStop { position: 1.0; color: Qt.tint(Qt.rgba(0.04, 0.03, 0.07, 0.94), Qt.alpha(win.accent, 0.10)) }
            }
            MouseArea { anchors.fill: parent; onClicked: win.close() }
        }

        // ── Ноты на фоне ─────────────────────────────────────────────────
        Item {
            id: notes
            anchors.fill: parent

            Component { id: noteComponent; FallingNote {} }
            Timer {
                // Чем громче музыка, тем чаще падают ноты.
                interval: 1100 - Spectrum.level * 500
                running: win.opened && Music.hasTrack && !Music.player.paused
                repeat: true
                triggeredOnStart: true
                onTriggered: {
                    if (notes.children.length > 16)
                        return
                    const size = 18 + Math.random() * 18
                    noteComponent.createObject(notes, {
                        kind: Math.floor(Math.random() * 5),
                        color: Qt.alpha(win.accentLight, 0.28 + Math.random() * 0.25),
                        size: size,
                        x: Math.random() * (notes.width - size),
                        fallTo: notes.height * (0.45 + Math.random() * 0.5)
                    })
                }
            }
        }

        // ── Орбита ───────────────────────────────────────────────────────
        readonly property real coverSize: Math.min(height * 0.40, width * 0.25)
        readonly property real orbitX: width * 0.31
        readonly property real orbitY: height * 0.46

        // Мягкое свечение цветом обложки за кольцом: радиальный градиент до прозрачности.
        Shape {
            width: root.coverSize * 2.4; height: width
            x: root.orbitX - width / 2; y: root.orbitY - height / 2
            opacity: 0.55 + Spectrum.bass * 0.45
            preferredRendererType: Shape.CurveRenderer
            ShapePath {
                strokeWidth: -1
                fillGradient: RadialGradient {
                    centerX: root.coverSize * 1.2; centerY: centerX; centerRadius: centerX
                    focalX: centerX; focalY: centerY
                    GradientStop { position: 0.0; color: Qt.alpha(win.accent, 0.30) }
                    GradientStop { position: 0.45; color: Qt.alpha(win.accent, 0.12) }
                    GradientStop { position: 1.0; color: "transparent" }
                }
                PathRectangle { width: root.coverSize * 2.4; height: width }
            }
        }

        SpectrumRing {
            id: ring
            width: root.coverSize + 2 * (tickGap + tickLength + 24)
            height: width
            x: root.orbitX - width / 2
            y: root.orbitY - height / 2
            radius: root.coverSize / 2 + 14
            tickGap: 10
            tickLength: root.coverSize * 0.17
            progress: win.progress
            trackColor: Qt.rgba(1, 1, 1, 0.16)
            arcColor: win.accent
            tickColor: Qt.alpha(win.accentLight, 0.9)

            // Клик по кольцу — перемотка в эту точку (угол от верха по часовой).
            MouseArea {
                anchors.centerIn: parent
                width: (ring.radius + 12) * 2; height: width
                enabled: Music.player.duration > 0
                cursorShape: Qt.PointingHandCursor
                onClicked: (mouse) => {
                    const dx = mouse.x - width / 2, dy = mouse.y - height / 2
                    const r = Math.hypot(dx, dy)
                    if (r < ring.radius - 12)
                        return Music.togglePause() // по обложке — пауза
                    let a = Math.atan2(dx, -dy)
                    if (a < 0) a += Math.PI * 2
                    Music.player.seek(a / (Math.PI * 2) * Music.player.duration)
                }
            }
        }

        // Обложка: «дышит» сама по себе и чуть сильнее — на басах.
        RoundedImage {
            id: cover
            width: root.coverSize; height: width
            x: root.orbitX - width / 2; y: root.orbitY - height / 2
            radius: width / 2
            source: Music.currentThumbnail
            property real breath: 0
            SequentialAnimation on breath {
                running: win.opened
                loops: Animation.Infinite
                NumberAnimation { to: 1; duration: 2600; easing.type: Easing.InOutSine }
                NumberAnimation { to: 0; duration: 2600; easing.type: Easing.InOutSine }
            }
            scale: 0.985 + breath * 0.025 + Spectrum.bass * 0.045
        }

        // Название и управление под орбитой.
        Column {
            anchors.horizontalCenter: ring.horizontalCenter
            y: ring.y + ring.height + 4
            width: root.coverSize * 1.6
            spacing: 6

            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: Music.currentTitle
                color: Theme.fg
                font.pixelSize: 24
                font.weight: Font.DemiBold
                elide: Text.ElideRight
            }
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                text: Music.currentArtist
                color: Theme.faint
                font.pixelSize: 15
                elide: Text.ElideRight
            }
            Row {
                anchors.horizontalCenter: parent.horizontalCenter
                spacing: 14
                topPadding: 8
                IconButton {
                    anchors.verticalCenter: parent.verticalCenter
                    iconName: "prev"; text: "Предыдущий"
                    implicitWidth: 44; implicitHeight: 44
                    onClicked: Music.previous()
                }
                IconButton {
                    anchors.verticalCenter: parent.verticalCenter
                    iconName: Music.player.paused || !Music.hasTrack ? "play" : "pause"
                    text: Music.player.paused ? "Играть" : "Пауза"
                    iconSize: 22; iconStroke: 2.5
                    iconColor: Theme.dark
                    baseColor: Theme.fg
                    hoverColor: Qt.rgba(1, 1, 1, 0.2)
                    implicitWidth: 54; implicitHeight: 54
                    onClicked: Music.togglePause()
                }
                IconButton {
                    anchors.verticalCenter: parent.verticalCenter
                    iconName: "next"; text: "Следующий"
                    implicitWidth: 44; implicitHeight: 44
                    onClicked: Music.next()
                }
            }
        }

        // ── Текст ────────────────────────────────────────────────────────
        Item {
            id: lyricsBox
            x: root.width * 0.56
            width: root.width * 0.38
            y: root.height * 0.12
            height: root.height * 0.76

            readonly property int fontSize: Math.round(Math.min(34, root.height * 0.032))
            readonly property int current: Lyrics.synced ? Lyrics.lineAt(clock.pos) : -1

            Text {
                anchors.centerIn: parent
                visible: Lyrics.status !== "found"
                text: !Music.hasTrack ? "" : Lyrics.status === "loading" ? "Ищу текст песни…"
                      : Lyrics.status === "notfound" ? "Текст песни не найден"
                      : "Текст появится, когда трек заиграет"
                color: Theme.faint
                font.pixelSize: 18
            }

            ListView {
                id: lines
                anchors.fill: parent
                visible: Lyrics.status === "found"
                model: Lyrics.lines
                clip: true
                interactive: false
                spacing: lyricsBox.fontSize * 0.55
                currentIndex: Math.max(0, lyricsBox.current)
                // Текущая строка — на 40% высоты: снизу видно, что будет дальше.
                highlightRangeMode: Lyrics.synced ? ListView.StrictlyEnforceRange : ListView.NoHighlightRange
                preferredHighlightBegin: height * 0.40
                preferredHighlightEnd: height * 0.40 + lyricsBox.fontSize * 3
                highlightMoveDuration: 700
                highlightMoveVelocity: -1

                // Без таймингов — текст сам медленно едет вверх вместе с треком.
                Binding on contentY {
                    when: !Lyrics.synced
                    value: Math.max(0, lines.contentHeight - lines.height) * win.progress
                }


                delegate: Item {
                    id: line
                    required property int index
                    required property var modelData
                    readonly property bool isCurrent: Lyrics.synced && index === lyricsBox.current
                    readonly property int distance: Lyrics.synced ? Math.abs(index - lyricsBox.current) : 0
                    // По id списка, а не ListView.view: при смене трека тот на миг пустой,
                    // привязка падала и строки оставались невидимыми.
                    width: lines.width
                    height: plain.implicitHeight

                    // Яркость по расстоянию от текущей строки (плавно меняется)…
                    property real emphasis: !Lyrics.synced ? 0.8 : isCurrent ? 1 : index < lyricsBox.current
                             ? Math.max(0.12, 0.38 - distance * 0.1) : Math.max(0.16, 0.6 - distance * 0.11)
                    Behavior on emphasis { NumberAnimation { duration: 500; easing.type: Easing.InOutQuad } }
                    // …и мягкое исчезание у верхнего и нижнего края — без масок и лишних слоёв.
                    readonly property real edgeFade: {
                        const view = lines
                        const top = y - view.contentY, bottom = view.height - (top + height)
                        return Math.max(0, Math.min(1, Math.min(top + height * 0.5, bottom + height * 0.5) / (view.height * 0.16)))
                    }
                    opacity: emphasis * edgeFade

                    // Обычная строка (и «подложка» под заливкой у текущей).
                    Text {
                        id: plain
                        width: parent.width
                        text: line.modelData.text
                        wrapMode: Text.WordWrap
                        color: line.isCurrent ? Qt.rgba(1, 1, 1, 0.32) : Theme.fg
                        font.pixelSize: lyricsBox.fontSize
                        font.weight: Font.DemiBold
                        visible: !line.isCurrent || words.count === 0
                    }

                    // Текущая строка: слово за словом заливается цветом.
                    Flow {
                        width: parent.width
                        visible: line.isCurrent && words.count > 0
                        spacing: 0
                        Repeater {
                            id: words
                            model: line.isCurrent ? line.modelData.words : []
                            Item {
                                id: word
                                required property var modelData
                                required property int index
                                readonly property real fill: Math.max(0, Math.min(1,
                                    (clock.pos - modelData.s) / Math.max(0.05, modelData.e - modelData.s)))
                                width: base.implicitWidth + space.implicitWidth
                                height: base.implicitHeight
                                Text {
                                    id: base
                                    text: word.modelData.t
                                    color: Qt.rgba(1, 1, 1, 0.32)
                                    font: plain.font
                                }
                                Text { id: space; text: " "; font: plain.font; visible: false }
                                // Залитая часть: тот же текст ярким цветом, обрезанный по ширине.
                                Item {
                                    width: base.implicitWidth * word.fill
                                    height: parent.height
                                    clip: true
                                    Text {
                                        text: word.modelData.t
                                        color: word.fill >= 1 ? Theme.fg : win.accentLight
                                        font: plain.font
                                        Behavior on color { ColorAnimation { duration: 400 } }
                                    }
                                }
                            }
                        }
                    }

                    MouseArea {
                        anchors.fill: parent
                        enabled: Lyrics.synced && line.modelData.time >= 0
                        cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                        onClicked: Music.player.seek(line.modelData.time)
                    }
                }
            }

        }

        // Закрыть.
        IconButton {
            anchors.top: parent.top
            anchors.right: parent.right
            anchors.margins: 24
            iconName: "close"
            text: "Закрыть (Esc)"
            baseColor: Qt.rgba(1, 1, 1, 0.08)
            onClicked: win.close()
        }
    }
}
