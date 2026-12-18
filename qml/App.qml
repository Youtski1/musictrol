import QtQuick
import QtCore
import QtQml.Models
import Musictrol

// Корень приложения: держит все окна-виджеты и связывает их.
QtObject {
    id: app

    property Settings lyricsPrefs: Settings {
        category: "Lyrics"
        property bool onWidget: true
    }

    property MusicPanel panel: MusicPanel {
        lyricsOnWidget: app.lyricsPrefs.onWidget
        onLyricsToggled: (on) => app.lyricsPrefs.onWidget = on
    }

    // Поведение капсулы в играх: "hud" | "hide" | "normal".
    property Settings gamePrefs: Settings {
        category: "Game"
        property string behavior: "hud"
    }

    // Капсулу можно выключить совсем.
    property Settings capsulePrefs: Settings {
        category: "CapsuleWindow"
        property bool enabled: true
    }

    // Меню музыки для игр: поверх затемнённой игры, с живой полосой, без смены фокуса.
    // Игровое меню создаётся только когда запущена полноэкранная игра,
    // и выгружается через минуту после выхода из неё (Alt+Tab не пересоздаёт).
    readonly property bool gameMenuNeeded: app.mini.gameMode || gameKeepAlive.running
                                           || (gamePanel !== null && gamePanel.opened)
    property Timer gameKeepAlive: Timer { interval: 60000 }
    property Connections gameWatch: Connections {
        target: app.mini
        function onGameModeChanged() { if (!app.mini.gameMode) app.gameKeepAlive.restart() }
    }
    property Instantiator gameMenu: Instantiator {
        model: 1
        active: app.gameMenuNeeded || app.snapshotArg > 0
        delegate: MusicPanel {
            gameMode: true
            lyricsOnWidget: app.lyricsPrefs.onWidget
            onLyricsToggled: (on) => app.lyricsPrefs.onWidget = on
        }
    }
    readonly property MusicPanel gamePanel: gameMenu.object as MusicPanel

    property MiniWidget mini: MiniWidget {
        panelOpen: app.panel.opened
        externalInteractive: app.gamePanel !== null && app.gamePanel.opened
        gameBehavior: app.gamePrefs.behavior
        cornerEnabled: app.capsulePrefs.enabled
        onTogglePanel: app.panel.toggle(screen)
    }

    property KaraokeOrbit karaoke: KaraokeOrbit {}

    property MainWidget mainWidget: MainWidget {
        onKaraokeRequested: app.karaoke.toggle(app.mainWidget.screen)
        onSearchRequested: app.panel.open(app.mini.screen)
        lyricsEnabled: app.lyricsPrefs.onWidget
        onDownloadsRequested: {
            app.panel.open(app.mini.screen)
            app.panel.setSection(app.panel.secDownloads)
        }
        onCapsuleRequested: app.mini.setWaveMode(!app.mini.waveMode)
        gameBehavior: app.gamePrefs.behavior
        onGameBehaviorChosen: (b) => app.gamePrefs.behavior = b
        capsuleEnabled: app.capsulePrefs.enabled
        onCapsuleEnabledChosen: (on) => app.capsulePrefs.enabled = on
    }

    // Глобальные горячие клавиши.
    property Connections hotkeys: Connections {
        target: GlobalHotkeys
        function onTriggered(id) {
            switch (id) {
            case "panel":
                // В игре — живая полоса с клавиатуры (игра остаётся активной),
                // иначе — панель музыки.
                if (app.gamePanel !== null && (app.mini.gameMode || app.gamePanel.opened)) {
                    app.gamePanel.toggle(app.mini.screen)
                } else {
                    app.panel.toggle(app.mini.screen)
                }
                break
            case "playPause": Music.togglePause(); break
            case "next": Music.next(); break
            case "prev": Music.previous(); break
            case "volUp":
                Music.player.muted = false
                Music.player.volume = Math.min(100, Music.player.volume + 5)
                break
            case "volDown": Music.player.volume = Math.max(0, Music.player.volume - 5); break
            case "wave": app.mini.setWaveMode(!app.mini.waveMode); break
            case "voice": Voice.toggle(); break
            }
        }
    }

    // Повторный запуск программы — открыть панель музыки.
    property Connections activation: Connections {
        target: AppSettings
        function onActivateRequested() { app.panel.open(app.mini.screen) }
    }

    // Режим разработчика: --voice-test — slowed-голос на 8 секунд, потом выход.
    property Timer voiceTestTimer: Timer {
        running: Qt.application.arguments.indexOf("--voice-test") > 0
        interval: 8000
        onRunningChanged: if (running) Voice.enabled = true
        onTriggered: { Voice.enabled = false; Qt.quit() }
    }

    // Режим разработчика: --karaoke-snapshot <папка> — последний трек без звука,
    // караоке и два снимка (в начале и в середине песни).
    readonly property int karaokeSnapArg: Qt.application.arguments.indexOf("--karaoke-snapshot")
    property Timer karaokeSnapTimer: Timer {
        running: app.karaokeSnapArg > 0
        interval: 1500
        repeat: true
        property int step: 0
        onTriggered: {
            const dir = Qt.application.arguments[app.karaokeSnapArg + 1]
            const save = (name) => app.karaoke.contentItem.grabToImage(r => r.saveToFile(dir + "/" + name + ".png"))
            const steps = [
                () => { Music.player.muted = true; Music.playFrom(Library.history, 0); app.karaoke.open(app.mini.screen); interval = 7000 },
                () => { Music.player.seek(Music.player.duration * 0.6); interval = 3000 },
                () => { save("karaoke-1"); Music.playFrom(Library.history, 1); interval = 8000 },
                () => { save("karaoke-2"); interval = 3000 },
                () => { save("karaoke-3"); interval = 800 },
                () => { Qt.quit() }
            ]
            steps[step++]()
        }
    }

    // Режим разработчика: --snapshot <папка> — снимки виджетов по шагам.
    readonly property int snapshotArg: Qt.application.arguments.indexOf("--snapshot")
    property Timer snapshotTimer: Timer {
        running: app.snapshotArg > 0
        interval: 2500
        repeat: true
        property int step: 0
        onTriggered: {
            const dir = Qt.application.arguments[app.snapshotArg + 1]
            const save = (win, name) => win.contentItem.grabToImage(r => r.saveToFile(dir + "/" + name + ".png"))
            const steps = [
                () => {
                    save(app.mainWidget, "player")
                    save(app.mini, "capsule-circle")
                    console.log("hotkeys:", JSON.stringify(GlobalHotkeys.actions.map(a => a.id + "=" + a.sequence + ":" + a.status)))
                    app.mainWidget.setSettingsOpen(true)
                    app.mainWidget.showHotkeysPage(true)
                    interval = 1500
                },
                () => {
                    save(app.mainWidget, "hotkeys")
                    app.mainWidget.setSettingsOpen(false)
                    app.mini.forceExpanded(true)
                    interval = 900
                },
                () => {
                    save(app.mini, "capsule-expanded")
                    app.mini.forceExpanded(false)
                    app.mini.setWaveMode(true)
                },
                () => {
                    app.gamePanel.open(app.mini.screen)
                    interval = 1500
                },
                () => {
                    app.gamePanel.contentItem.grabToImage(r => r.saveToFile(dir + "/game-menu.png"))
                    app.gamePanel.close()
                    interval = 900
                },
                () => {
                    save(app.mini, "capsule-wave")
                    app.mini.setWaveMode(false)
                    app.mini.previewInteractive = true
                    interval = 1200
                },
                () => {
                    save(app.mini, "game-interactive")
                    app.mini.query = "дора"
                    app.mini.lastQuery = "дора"
                    Music.search("дора")
                    interval = 6000
                },
                () => {
                    save(app.mini, "game-search")
                    app.panel.open(app.mini.screen)
                    interval = 1200
                },
                () => {
                    app.mini.previewInteractive = false
                    app.panel.contentItem.grabToImage(r => { r.saveToFile(dir + "/panel.png"); Qt.quit() })
                    stop()
                }
            ]
            steps[step++]()
        }
    }
}
