// One app of the library (the W10M shell's AppDetailScreen): open it, put it on the home screen, its settings, its
// data, take it away; what Megler read of its APK.
import bb.cascades 1.3
import bb.cascades.pickers 1.0
import bb.system 1.2

Page {
    id: page
    property string pkg
    property variant nav
    property variant a: ({})

    function update() {
        a = megler.app(pkg);
        if (!a.package) {
            title.title = megler.t("app.gone.title");
            return;
        }
        title.title = a.label;
    }

    onPkgChanged: update()

    titleBar: TitleBar {
        id: title
    }

    ScrollView {
        Container {
            leftPadding: 30
            rightPadding: 30
            topPadding: 20
            bottomPadding: 40
            Container {
                layout: StackLayout {
                    orientation: LayoutOrientation.LeftToRight
                }
                ImageView {
                    imageSource: a.icon || ""
                    preferredWidth: 144
                    preferredHeight: 144
                    scalingMethod: ScalingMethod.AspectFit
                }
                Container {
                    leftPadding: 20
                    verticalAlignment: VerticalAlignment.Center
                    Label {
                        text: a.label || ""
                        textStyle.base: SystemDefaults.TextStyles.TitleText
                    }
                    Label {
                        text: (a.version || "") + "  " + (a.package || "")
                        textStyle.base: SystemDefaults.TextStyles.SubtitleText
                        multiline: true
                    }
                }
            }
            Label {
                text: a.home ? megler.tf("app.state.installed", { "version": (a.homeVersion || "").split(" ").pop() || megler.version }) : megler.t("app.state.notInstalled")
                multiline: true
            }
            Label {
                visible: a.read && !a.runnable
                text: megler.tf("app.footer.cannotRun", { "why": a.reason || "" })
                multiline: true
                textStyle.color: Color.Red
            }
            Label {
                visible: megler.busy
                text: megler.status
                multiline: true
                textStyle.base: SystemDefaults.TextStyles.SubtitleText
            }
            // An app that Megler brings and the library has not (Android's Settings): there is nothing to do with it but this.
            Button {
                visible: a.brought == true
                text: megler.t("install.button")
                horizontalAlignment: HorizontalAlignment.Fill
                enabled: !megler.busy
                onClicked: megler.installBrought(pkg)
            }
            Button {
                visible: !a.brought
                text: megler.t("bb10.open")
                horizontalAlignment: HorizontalAlignment.Fill
                enabled: a.runnable == true
                onClicked: megler.open(pkg)
            }
            Button {
                visible: !a.brought
                text: a.home ? megler.t("bb10.home.again") : megler.t("bb10.home")
                horizontalAlignment: HorizontalAlignment.Fill
                enabled: a.runnable == true
                onClicked: megler.installHome(pkg)
            }
            Button {
                visible: !a.brought
                text: megler.t("app.settings")
                horizontalAlignment: HorizontalAlignment.Fill
                onClicked: {
                    var p = appSettingsDef.createObject();
                    p.pkg = pkg;
                    p.appLabel = a.label;
                    p.ready = true;
                    nav.push(p);
                }
            }
            // What its files take, as its own app last measured them going out of sight (the player's storage.txt).
            Label {
                property variant sizes: megler.storageSizes(pkg)
                visible: sizes.at != undefined && sizes.at != ""
                text: visible ? megler.tf("bb10.app.storage", { "data": sizes.data, "cache": sizes.cache, "at": sizes.at }) : ""
                multiline: true
                textStyle.base: SystemDefaults.TextStyles.SubtitleText
            }
            Button {
                visible: !a.brought
                text: megler.t("app.clearCache")
                horizontalAlignment: HorizontalAlignment.Fill
                onClicked: {
                    ask.what = "cache";
                    ask.title = megler.tf("app.clearCache.title", { "app": a.label });
                    ask.body = megler.tf("app.clearCache.message", { "package": pkg });
                    ask.show();
                }
            }
            Button {
                visible: !a.brought
                text: megler.t("app.clearData")
                horizontalAlignment: HorizontalAlignment.Fill
                onClicked: {
                    ask.what = "data";
                    ask.title = megler.tf("app.clearData.title", { "app": a.label });
                    ask.body = megler.t("app.clearData.message");
                    ask.show();
                }
            }
            Button {
                visible: a.home == true
                text: megler.t("bb10.uninstallHome")
                horizontalAlignment: HorizontalAlignment.Fill
                onClicked: {
                    ask.what = "uninstall";
                    ask.title = megler.tf("uninstall.confirm.title", { "app": a.label });
                    ask.body = megler.t("app.uninstall.message");
                    ask.show();
                }
            }
            Button {
                visible: !a.brought
                text: megler.t("app.removeFromLibrary")
                horizontalAlignment: HorizontalAlignment.Fill
                onClicked: {
                    ask.what = "remove";
                    ask.title = megler.tf("app.remove.title", { "app": a.label });
                    ask.body = megler.t("app.remove.message");
                    ask.show();
                }
            }
            // Data from a ZIP (the W10M shell's installDataZip): a game's OBB and Android/data, or a ZIP into /sdcard.
            Button {
                visible: !a.brought
                text: megler.t("app.dataZip")
                horizontalAlignment: HorizontalAlignment.Fill
                onClicked: {
                    ask.what = "data-zip";
                    ask.title = megler.tf("app.dataZip.title", { "app": a.label });
                    ask.body = megler.tf("app.dataZip.message", { "package": pkg });
                    ask.show();
                }
            }
            Button {
                visible: !a.brought
                text: megler.t("app.sdcardZip")
                horizontalAlignment: HorizontalAlignment.Fill
                onClicked: {
                    zipPicker.zipMode = "sdcard";
                    zipPicker.open();
                }
            }
            Button {
                visible: !a.brought
                text: megler.t("app.sdcardRemove")
                horizontalAlignment: HorizontalAlignment.Fill
                onClicked: {
                    ask.what = "sdcard-remove";
                    ask.title = megler.tf("app.sdcard.remove.title", { "app": a.label });
                    ask.body = megler.tf("app.sdcard.remove", { "app": a.label, "list": "" });
                    ask.show();
                }
            }
            Button {
                visible: !a.brought
                text: megler.t("bb10.log")
                horizontalAlignment: HorizontalAlignment.Fill
                onClicked: {
                    var p = logDef.createObject();
                    p.pkg = pkg;
                    nav.push(p);
                }
            }
            Header {
                visible: !a.brought
                title: megler.t("app.about")
            }
            Label {
                visible: !a.brought
                multiline: true
                text: megler.t("app.about.version") + ": " + (a.version || "") + " (" + (a.versionCode || "") + ")\n"
                    + megler.t("app.about.abi") + ": " + (a.abi || megler.t("app.about.noAbi")) + "\n"
                    + megler.t("app.about.engine") + ": " + (a.engine || "") + "\n"
                    + megler.t("app.about.sdk") + ": " + megler.tf("app.about.sdkLevels", { "min": a.minSdk || "?", "target": a.targetSdk || "?" }) + "\n"
                    + megler.t("app.about.activity") + ": " + (a.activity || "") + "\n"
                    + (a.nativeLibrary ? megler.t("app.about.nativeLibrary") + ": " + a.nativeLibrary + "\n" : "")
                    + (a.splits ? megler.t("app.about.splits") + ": " + megler.t("bb10.yes") + "\n" : "")
            }
            Label {
                visible: !a.brought
                multiline: true
                text: megler.t("bb10.home.footer")
                textStyle.base: SystemDefaults.TextStyles.SubtitleText
            }
        }
    }

    attachedObjects: [
        ComponentDefinition {
            id: appSettingsDef
            source: "AppSettingsPage.qml"
        },
        ComponentDefinition {
            id: logDef
            source: "LogPage.qml"
        },
        SystemDialog {
            id: ask
            property string what
            confirmButton.label: megler.t("common.ok")
            cancelButton.label: megler.t("common.cancel")
            onFinished: {
                if (value != SystemUiResult.ConfirmButtonSelection) return;
                if (what == "cache") megler.clearCache(pkg);
                else if (what == "data") megler.clearData(pkg);
                else if (what == "uninstall") megler.uninstall(pkg);
                else if (what == "remove") megler.remove(pkg);
                else if (what == "data-zip") {
                    zipPicker.zipMode = "data";
                    zipPicker.open();
                } else if (what == "sdcard-remove") megler.dataZip(pkg, "", "remove", "");
            }
        },
        FilePicker {
            id: zipPicker
            property string zipMode
            type: FileType.Other
            title: megler.t("app.pickZip")
            mode: FilePickerMode.Picker
            filter: [ "*.zip", "*.ZIP" ]
            directories: [ "/accounts/1000/shared/downloads" ]
            onFileSelected: {
                if (selectedFiles.length == 0) return;
                if (zipPicker.zipMode == "sdcard") {
                    folder.zip = selectedFiles[0];
                    folder.inputField.defaultText = pkg.indexOf("com.gameloft.android.ANMP.Gloft") == 0 && pkg.length > 31 ? "gameloft/games/" + pkg.substring(31) + "/main" : "";
                    folder.body = megler.tf("app.sdcardZip.message", { "app": a.label });
                    folder.show();
                } else megler.dataZip(pkg, selectedFiles[0], "data", "");
            }
        },
        SystemPrompt {
            id: folder
            property string zip
            title: megler.t("app.sdcardZip.title")
            confirmButton.label: megler.t("app.sdcardZip")
            cancelButton.label: megler.t("common.cancel")
            onFinished: {
                if (value != SystemUiResult.ConfirmButtonSelection) return;
                var f = inputFieldTextEntry().replace(/^[\/ ]+|[\/ ]+$/g, "");
                megler.dataZip(pkg, folder.zip, "sdcard", f);
            }
        },
        SystemDialog {
            id: told
            confirmButton.label: megler.t("common.ok")
            cancelButton.label: ""
        }
    ]

    // What a ZIP step did, said as the W10M shell says it (the core's JSON after "result: ").
    function zipDone(what, p, ok, message) {
        if (p != pkg || (what != "data-zip" && what != "sdcard-zip" && what != "sdcard-remove")) return;
        var at = message.indexOf("result: "), r = null;
        if (at >= 0) {
            try { r = JSON.parse(message.substring(at + 8).split("\n")[0]); } catch (e) { r = null; }
        }
        if (!ok || !r || !r.ok) {
            told.title = megler.t("app.data.failed");
            told.body = r && r.error ? r.error : (ok ? megler.t("app.data.zipUnreadable") : message);
        } else if (what == "sdcard-remove") {
            told.title = r.failed ? megler.t("app.sdcard.partly.title") : megler.t("app.sdcard.removed.title");
            told.body = r.failed ? megler.tn("app.sdcard.partly", r.failed, {}) : r.files ? megler.tn("app.sdcard.removed", r.files, { "size": Math.round((r.bytes || 0) / 1048576) + " MB" })
                : megler.tf("app.sdcard.nothing", { "app": a.label });
        } else {
            told.title = megler.t("app.data.installed");
            told.body = what == "sdcard-zip" ? megler.tn("app.data.doneSdcard", r.files, { "size": Math.round(r.bytes / 1048576) + " MB", "folder": "/sdcard" })
                : megler.tn("app.data.done", r.files, { "size": Math.round(r.bytes / 1048576) + " MB", "obbs": r.obbs, "app": a.label })
                    + (r["private"] ? " " + megler.tn("app.data.private", r["private"], { "app": a.label }) : "");
        }
        told.show();
    }

    onCreationCompleted: {
        megler.appsChanged.connect(update);
        megler.finished.connect(zipDone);
    }
}
