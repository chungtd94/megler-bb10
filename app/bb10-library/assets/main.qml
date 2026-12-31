// Megler's library: the apps added to it, what is being done, and the way to add more (the W10M shell's LibraryScreen).
import bb.cascades 1.3
import bb.system 1.2
import bb.cascades.pickers 1.0
import "notes.js" as Notes

NavigationPane {
    id: nav

    property int shown: -1

    // (Asked after every step of the library's and every compile: the list is made anew, and goes to its top, only where an app of it is another.)
    function showApps() {
        if (shown == megler.appsRevision) return;
        shown = megler.appsRevision;
        appsModel.clear();
        appsModel.append(megler.apps);
        emptyBox.visible = megler.apps.length == 0;
    }

    onPopTransitionEnded: page.destroy()

    Page {
        id: libraryPage
        titleBar: TitleBar {
            title: "Megler"
        }
        Container {
            layout: StackLayout {}
            Container {
                visible: megler.busy
                leftPadding: 20
                rightPadding: 20
                topPadding: 10
                layout: StackLayout {
                    orientation: LayoutOrientation.LeftToRight
                }
                ActivityIndicator {
                    running: megler.busy
                    preferredWidth: 60
                    preferredHeight: 60
                }
                Label {
                    text: megler.status
                    multiline: true
                    verticalAlignment: VerticalAlignment.Center
                    layoutProperties: StackLayoutProperties {
                        spaceQuota: 1
                    }
                }
                Button {
                    visible: megler.otaRuns
                    text: megler.t("ota.stop")
                    preferredWidth: 220
                    verticalAlignment: VerticalAlignment.Center
                    onClicked: megler.stopOta()
                }
            }
            Container {
                visible: megler.outdated > 0
                leftPadding: 20
                rightPadding: 20
                topPadding: 10
                Label {
                    text: megler.tn("library.outdated", megler.outdated, {})
                    multiline: true
                }
                Button {
                    text: megler.t("library.updateAll")
                    horizontalAlignment: HorizontalAlignment.Fill
                    onClicked: megler.updateAll()
                }
            }
            Container {
                visible: megler.setting("megler.googlePlay") == "yes" && !megler.googleServicesInstalled() && megler.googlePlayBundled()
                leftPadding: 20
                rightPadding: 20
                Label {
                    text: megler.t("googlePlay.pending")
                    multiline: true
                    textStyle.base: SystemDefaults.TextStyles.SubtitleText
                }
            }
            Container {
                id: emptyBox
                visible: false
                leftPadding: 30
                rightPadding: 30
                topPadding: 40
                Label {
                    text: megler.t("library.empty.title")
                    textStyle.base: SystemDefaults.TextStyles.TitleText
                }
                Label {
                    text: megler.t("library.empty")
                    multiline: true
                }
                Button {
                    text: megler.t("library.installApk")
                    horizontalAlignment: HorizontalAlignment.Fill
                    onClicked: picker.open()
                }
                Button {
                    text: megler.t("bb10.findDownloads")
                    horizontalAlignment: HorizontalAlignment.Fill
                    onClicked: nav.findDownloads()
                }
            }
            ListView {
                id: list
                dataModel: ArrayDataModel {
                    id: appsModel
                }
                listItemComponents: [
                    ListItemComponent {
                        type: ""
                        StandardListItem {
                            title: ListItemData.label
                            description: ListItemData.state
                            // (Its number alone: "55.0.19-34 [0] [PR] 1042324153" left "Google Play Stor" of the name. The app's page has it whole.)
                            status: ("" + ListItemData.version).split(" ")[0]
                            imageSource: ListItemData.icon
                        }
                    }
                ]
                onTriggered: {
                    var a = dataModel.data(indexPath);
                    var page = appPageDef.createObject();
                    page.nav = nav;
                    page.pkg = a.package;
                    nav.push(page);
                }
            }
        }
        actions: [
            ActionItem {
                title: megler.t("library.installApk")
                imageSource: "asset:///images/add.png"
                ActionBar.placement: ActionBarPlacement.OnBar
                onTriggered: picker.open()
            },
            ActionItem {
                title: megler.t("bb10.findDownloads")
                imageSource: "asset:///images/downloads.png"
                ActionBar.placement: ActionBarPlacement.OnBar
                onTriggered: nav.findDownloads()
            },
            ActionItem {
                title: megler.t("bb10.settings")
                imageSource: "asset:///images/settings.png"
                ActionBar.placement: ActionBarPlacement.OnBar
                onTriggered: {
                    var p = settingsPageDef.createObject();
                    p.nav = nav;
                    nav.push(p);
                }
            },
            ActionItem {
                title: megler.t("bb10.refresh")
                onTriggered: megler.refresh()
            },
            ActionItem {
                title: megler.t("bb10.log")
                onTriggered: nav.push(logPageDef.createObject())
            }
        ]
    }

    function freeSpace() {
        var p = freeSpacePageDef.createObject();
        p.nav = nav;
        nav.push(p);
    }

    // Android's Settings, "App permissions": an app's settings, which have them, or the apps to choose one of.
    function permissions(pkg) {
        while (nav.count() > 1) {
            var last = nav.at(nav.count() - 1);
            nav.remove(last);
            last.destroy();
        }
        if (!pkg) {
            toast.body = megler.t("bb10.permissions.choose");
            toast.show();
            return;
        }
        var p = appSettingsPageDef.createObject();
        p.pkg = pkg;
        p.appLabel = megler.app(pkg).label;
        p.ready = true;
        nav.push(p);
    }

    function findDownloads() {
        var files = megler.downloads();
        found.clearList();
        found.files = files;
        if (files.length == 0) {
            toast.body = megler.t("bb10.findDownloads.none");
            toast.show();
            return;
        }
        for (var i = 0; i < files.length; i++) found.appendItem(files[i].replace(/^.*\//, ""));
        found.show();
    }

    attachedObjects: [
        ComponentDefinition {
            id: appPageDef
            source: "AppPage.qml"
        },
        ComponentDefinition {
            id: settingsPageDef
            source: "SettingsPage.qml"
        },
        ComponentDefinition {
            id: appSettingsPageDef
            source: "AppSettingsPage.qml"
        },
        ComponentDefinition {
            id: logPageDef
            source: "LogPage.qml"
        },
        ComponentDefinition {
            id: freeSpacePageDef
            source: "FreeSpacePage.qml"
        },
        FilePicker {
            id: picker
            type: FileType.Other
            title: megler.t("library.installApk")
            mode: FilePickerMode.Picker
            filter: [ "*.apk", "*.apks", "*.xapk", "*.apkm" ]
            directories: [ "/accounts/1000/shared/downloads" ]
            onFileSelected: {
                if (selectedFiles.length > 0) megler.addFile(selectedFiles[0]);
            }
        },
        SystemListDialog {
            id: found
            property variant files: []
            title: megler.t("bb10.findDownloads")
            selectionMode: ListSelectionMode.Multiple
            confirmButton.label: megler.t("install.button")
            cancelButton.label: megler.t("common.cancel")
            onFinished: {
                if (value != SystemUiResult.ConfirmButtonSelection) return;
                var picked = selectedIndices;
                for (var i = 0; i < picked.length; i++) megler.addFile(files[picked[i]]);
            }
        },
        SystemToast {
            id: toast
        },
        SystemDialog {
            id: googlePlay
            title: megler.t("googlePlay.title")
            body: megler.t("googlePlay.message") + "\n\n" + megler.t("googlePlay.slow")
            confirmButton.label: megler.t("googlePlay.install")
            cancelButton.label: megler.t("googlePlay.microg")
            onFinished: if (value == SystemUiResult.ConfirmButtonSelection || value == SystemUiResult.CancelButtonSelection) megler.answerGooglePlay(value == SystemUiResult.ConfirmButtonSelection)
        },
        SystemDialog {
            id: otaOffer
            property string version
            title: "Megler " + version
            confirmButton.label: megler.t("ota.download")
            cancelButton.label: megler.t("ota.later")
            onFinished: if (value == SystemUiResult.ConfirmButtonSelection) megler.downloadOta()
        },
        SystemDialog {
            id: failed
            confirmButton.label: megler.t("common.ok")
            cancelButton.label: ""
        }
    ]

    onCreationCompleted: {
        showApps();
        megler.askGooglePlay.connect(function () { googlePlay.show(); });
        megler.askFreeSpace.connect(function () { nav.freeSpace(); });
        megler.askPermissions.connect(function (pkg) { nav.permissions(pkg); });
        megler.cacheCleared.connect(function (pkg, done) {
            toast.body = megler.tf(done ? "app.clearCache.done" : "app.clearCache.asked", { "app": megler.app(pkg).label || pkg });
            toast.show();
        });
        megler.otaOffer.connect(function (version, size, notes) {
            var news = Notes.plain(notes, megler.languageName(), 1500);
            otaOffer.version = version;
            otaOffer.body = megler.tf("bb10.ota.offer", { "version": version, "current": megler.version, "size": size })
                + (news ? "\n\n" + megler.t("ota.offer.news") + "\n" + news : "");
            otaOffer.show();
        });
        megler.appsChanged.connect(showApps);
        megler.finished.connect(function (what, pkg, ok, message) {
            if (what == "inbox" || what == "android-root" || what == "root-check" || what == "ota") {
                if (!ok) {
                    failed.title = megler.t("bb10.failed.title");
                    failed.body = message;
                    failed.show();
                }
                return;
            }
            if (ok) {
                if (what == "import") toast.body = megler.tf("bb10.done.import", { "app": megler.app(pkg).label || pkg });
                else if (what == "home") toast.body = megler.tf("bb10.done.home", { "app": megler.app(pkg).label || pkg });
                else if (what == "save-logs") toast.body = megler.tf("bb10.log.saved", { "name": message.replace(/[\s\S]*saved: /, "").replace(/\n[\s\S]*/, "") });
                else if (what == "clear-data") toast.body = megler.tf("app.clearData.asked", { "app": megler.app(pkg).label || pkg });
                else if (what == "remove") toast.body = megler.t("app.gone");
                else if (what == "uninstall") toast.body = megler.t("separate.uninstalled");
                else return;
                toast.show();
            } else {
                failed.title = megler.t("bb10.failed.title");
                failed.body = message;
                failed.show();
            }
        });
    }
}
