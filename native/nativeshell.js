const features = [
    "filedownload",
    "displaylanguage",
    "htmlaudioautoplay",
    "htmlvideoautoplay",
    "externallinks",
    "clientsettings",
    "multiserver",
    "exitmenu",
    "remotecontrol",
    "fullscreenchange",
    "remotevideo",
    "displaymode",
    "screensaver",
    "fileinput"
];

const getPlugins = () => {
    const basePlugins = [
        'inputPlugin',
        'updatePlugin',
        'desktopCastPlayer'
    ];

    const mpvEnabled = jmpInfo.settings?.main?.enableMPV !== false;
    if (mpvEnabled) {
        return [
            'mpvVideoPlayer',
            'mpvAudioPlayer',
            ...basePlugins
        ];
    }

    return basePlugins;
};

const plugins = getPlugins();

window.jmpPlaybackServerAddress = (item) => {
    const client = window.ApiClient;
    return item?.ServerId && client?.serverId?.() === item.ServerId
        ? client.serverAddress()
        : '';
};

// Plugins are bundled, return class directly
for (const plugin of plugins) {
    window[plugin] = () => {
        return window["_" + plugin];
    };
}

window.NativeShell = {
    openUrl(url, target) {
        window.api.system.openExternalUrl(url);
    },

    downloadFile(downloadInfo) {
        window.api.system.openExternalUrl(downloadInfo.url);
    },

    openClientSettings() {
        showSettingsModal();
    },

    getPlugins() {
        return plugins;
    }
};

function getDeviceProfile() {
    const CodecProfiles = [];

    // The server lets the first matching profile set the transcode range type, so the wider DOVI exclusion must not precede SDR-only.
    if (jmpInfo.settings.video.force_transcode_hdr) {
        CodecProfiles.push({
            'Type': 'Video',
            'Conditions': [
                {
                    'Condition': 'Equals',
                    'Property': 'VideoRangeType',
                    'Value': 'SDR'
                }
            ]
        });
    } else if (jmpInfo.settings.video.force_transcode_dovi) {
        CodecProfiles.push({
            'Type': 'Video',
            'Conditions': [
                {
                    'Condition': 'NotEquals',
                    'Property': 'VideoRangeType',
                    'Value': 'DOVI'
                }
            ]
        });
    }

    if (jmpInfo.settings.video.force_transcode_hi10p) {
        CodecProfiles.push({
            'Type': 'Video',
            'Conditions': [
                {
                    'Condition': 'LessThanEqual',
                    'Property': 'VideoBitDepth',
                    'Value': '8',
                }
            ]
        });
    }

    if (jmpInfo.settings.video.force_transcode_hevc) {
        CodecProfiles.push({
            'Type': 'Video',
            'Codec': 'hevc',
            'Conditions': [
                {
                    'Condition': 'Equals',
                    'Property': 'Width',
                    'Value': '0',
                }
            ],
        });
        CodecProfiles.push({
            'Type': 'Video',
            'Codec': 'h265',
            'Conditions': [
                {
                    'Condition': 'Equals',
                    'Property': 'Width',
                    'Value': '0',
                }
            ],
        });
    }

    if (jmpInfo.settings.video.force_transcode_av1) {
        CodecProfiles.push({
            'Type': 'Video',
            'Codec': 'av1',
            'Conditions': [
                {
                    'Condition': 'Equals',
                    'Property': 'Width',
                    'Value': '0',
                }
            ],
        });
    }

    if (jmpInfo.settings.video.force_transcode_4k) {
        CodecProfiles.push({
            'Type': 'Video',
            'Conditions': [
                {
                    'Condition': 'LessThanEqual',
                    'Property': 'Width',
                    'Value': '1920',
                },
                {
                    'Condition': 'LessThanEqual',
                    'Property': 'Height',
                    'Value': '1080',
                }
            ]
        });
    }

    const DirectPlayProfiles = [{ 'Type': 'Audio' }, { 'Type': 'Photo' }];

    if (!jmpInfo.settings.video.always_force_transcode) {
        DirectPlayProfiles.push({ 'Type': 'Video' });
    }

    return {
        'Name': 'Jellyfin Desktop',
        'MaxStaticBitrate': 1000000000,
        'MusicStreamingTranscodingBitrate': 1280000,
        'TimelineOffsetSeconds': 5,
        'TranscodingProfiles': [
            { 'Type': 'Audio' },
            {
                'Container': 'ts',
                'Type': 'Video',
                'Protocol': 'hls',
                'AudioCodec': 'aac,mp3,ac3,opus,vorbis',
                // force_transcode_hevc blocks HEVC with a 'Width Equals 0'
                // codec profile. If HEVC were also a transcode target, the
                // server would apply that profile to the transcode and set
                // MaxWidth=0, disabling scaling (force_transcode_4k ignored).
                'VideoCodec': jmpInfo.settings.video.allow_transcode_to_hevc &&
                    !jmpInfo.settings.video.force_transcode_hevc
                    ? (
                        jmpInfo.settings.video.prefer_transcode_to_h265
                            ? 'h265,hevc,h264,mpeg4,mpeg2video'
                            : 'h264,h265,hevc,mpeg4,mpeg2video'
                    )
                    : 'h264,mpeg4,mpeg2video',
                'MaxAudioChannels': jmpInfo.settings.audio.channels === "2.0" ? '2' : '6'
            },
            { 'Container': 'jpeg', 'Type': 'Photo' }
        ],
        DirectPlayProfiles,
        'ResponseProfiles': [],
        'ContainerProfiles': [],
        CodecProfiles,
        'SubtitleProfiles': [
            { 'Format': 'srt', 'Method': 'External' },
            { 'Format': 'srt', 'Method': 'Embed' },
            { 'Format': 'ass', 'Method': 'External' },
            { 'Format': 'ass', 'Method': 'Embed' },
            { 'Format': 'sub', 'Method': 'Embed' },
            { 'Format': 'sub', 'Method': 'External' },
            { 'Format': 'ssa', 'Method': 'Embed' },
            { 'Format': 'ssa', 'Method': 'External' },
            { 'Format': 'smi', 'Method': 'Embed' },
            { 'Format': 'smi', 'Method': 'External' },
            { 'Format': 'pgssub', 'Method': 'Embed' },
            { 'Format': 'dvdsub', 'Method': 'Embed' },
            { 'Format': 'dvbsub', 'Method': 'Embed' },
            { 'Format': 'pgs', 'Method': 'Embed' }
        ]
    };
}

async function createApi() {
    // Can't append script until document exists
    await new Promise(resolve => {
        document.addEventListener('DOMContentLoaded', resolve);
    });

    // The app connects its objects just after this page replaced one on another site
    // (coming back from a sign-in page), so ask again until they are there.
    for (;;) {
        const channel = await new Promise((resolve) => {
            /*global QWebChannel */
            new QWebChannel(window.qt.webChannelTransport, resolve);
        });
        if (channel.objects.system) {
            return channel.objects;
        }
        await new Promise((resolve) => setTimeout(resolve, 20));
    }
}

let rawSettings = {};
Object.assign(rawSettings, jmpInfo.settings);
const settingsFromStorage = window.sessionStorage.getItem('settings');
if (settingsFromStorage) {
    rawSettings = JSON.parse(settingsFromStorage);
    Object.assign(jmpInfo.settings, rawSettings);
}

const settingsDescriptionsFromStorage = window.sessionStorage.getItem('settingsDescriptions');
if (settingsDescriptionsFromStorage) {
    jmpInfo.settingsDescriptions = JSON.parse(settingsDescriptionsFromStorage);
}

jmpInfo.settingsDescriptionsUpdate = [];
jmpInfo.settingsUpdate = [];
window.apiPromise = createApi();
window.initCompleted = new Promise(async (resolve) => {
    window.api = await window.apiPromise;

    // Refresh settings and descriptions from the native side. The native shell
    // script may have been generated before mpv discovered the audio devices
    // (which populates the device dropdown), and sessionStorage can contain
    // stale values from an older run.
    const [nativeSettings, nativeDescriptions, nativeSections] = await Promise.all([
        new Promise(resolve => window.api.settings.allValues("", resolve)),
        new Promise(resolve => window.api.settings.settingDescriptions(resolve)),
        new Promise(resolve => window.api.settings.orderedSections(resolve))
    ]);

    if (nativeSettings && Object.keys(nativeSettings).length > 0) {
        rawSettings = nativeSettings;
    }

    if (Array.isArray(nativeDescriptions)) {
        const descriptions = {};
        for (const section of nativeDescriptions) {
            descriptions[section.key] = section.settings;
        }

        jmpInfo.settingsDescriptions = descriptions;
    }

    if (Array.isArray(nativeSections)) {
        jmpInfo.sections = nativeSections;
    }

    window.sessionStorage.setItem("settings", JSON.stringify(rawSettings));
    window.sessionStorage.setItem("settingsDescriptions", JSON.stringify(jmpInfo.settingsDescriptions));

    const settingUpdate = (section, key) => (
        (data) => new Promise(resolve => {
            rawSettings[section][key] = data;
            window.sessionStorage.setItem("settings", JSON.stringify(rawSettings));
            window.api.settings.setValue(section, key, data, resolve);
        })
    );
    const setSetting = (section, key) => {
        Object.defineProperty(jmpInfo.settings[section], key, {
            set: settingUpdate(section, key),
            get: () => rawSettings[section][key]
        });
    };
    for (const settingGroup of Object.keys(rawSettings)) {
        jmpInfo.settings[settingGroup] = {};
        for (const setting of Object.keys(rawSettings[settingGroup])) {
            setSetting(settingGroup, setting);
        }
    }
    window.api.settings.sectionValueUpdate.connect(
        (section, data) => {
            Object.assign(rawSettings[section], data);
            for (const callback of jmpInfo.settingsUpdate) {
                try {
                    callback(section, data);
                } catch (e) {
                    console.error("Update handler failed:", e);
                }
            }

            // Settings will be outdated if page reloads, so save them to session storage
            window.sessionStorage.setItem("settings", JSON.stringify(rawSettings));
        }
    );
    window.api.settings.groupUpdate.connect(
        (section, data) => {
            jmpInfo.settingsDescriptions[section] = data.settings;
            for (const callback of jmpInfo.settingsDescriptionsUpdate) {
                try {
                    callback(section, data);
                } catch (e) {
                    console.error("Description update handler failed:", e);
                }
            }

            // Settings will be outdated if page reloads, so save them to session storage
            window.sessionStorage.setItem("settingsDescriptions", JSON.stringify(jmpInfo.settingsDescriptions));
        }
    );

    // Sync cursor visibility with jellyfin-web's mouse idle state. The body's
    // classes change for many reasons; tell the app only when idle changes.
    let cursorIdle = null; // unknown: the first change always syncs
    const observer = new MutationObserver(() => {
        const isIdle = document.body.classList.contains('mouseIdle');
        if (isIdle !== cursorIdle) {
            cursorIdle = isIdle;
            window.api.window.setCursorVisibility(!isIdle);
        }
    });
    observer.observe(document.body, { attributes: true, attributeFilter: ['class'] });

    resolve();
});

window.NativeShell.AppHost = {
    init() {
        return Promise.resolve({
            deviceName: jmpInfo.deviceName,
            appName: "Jellyfin Desktop",
            appVersion: jmpInfo.version
        });
    },
    getDefaultLayout() {
        return jmpInfo.mode;
    },
    supports(command) {
        return features.includes(command.toLowerCase());
    },
    getDeviceProfile,
    getSyncProfile: getDeviceProfile,
    appName() {
        return "Jellyfin Desktop";
    },
    appVersion() {
        return jmpInfo.version;
    },
    deviceName() {
        return jmpInfo.deviceName;
    },
    exit() {
        window.api.system.exit();
    }
};

// Styles for Client Settings, added to the page once.
function addSettingsStyles() {
    if (document.getElementById("jmpSettingsStyles")) return;
    const style = document.createElement("style");
    style.id = "jmpSettingsStyles";
    style.textContent = `
        #jmpSettingsDialog .formDialogHeader { display: flex; align-items: center; }
        #jmpSettingsDialog .formDialogHeader .btnCancel { margin: 0 0.5em 0 0.2em; }
        #jmpSettingsDialog .settingHelp { margin-top: 0.4em; white-space: pre-line; }
        #jmpSettingsDialog legend h4 { font-weight: 400; }`;
    document.head.appendChild(style);
}

// Shows or hides a control. Jellyfin's button styles set display, which
// overrides the hidden attribute alone.
function setShown(element, shown) {
    element.hidden = !shown;
    element.style.display = shown ? "" : "none";
}

let settingsModalOpen = null;

async function showSettingsModal() {
    await initCompleted;
    if (settingsModalOpen) {
        settingsModalOpen.focus();
        return;
    }
    addSettingsStyles();

    const opener = document.activeElement;
    const modalContainer = document.createElement("div");
    modalContainer.className = "dialogContainer";
    modalContainer.style.backgroundColor = "rgba(0,0,0,0.5)";
    modalContainer.addEventListener("click", e => {
        if (e.target == modalContainer) {
            close();
        }
    });
    document.body.appendChild(modalContainer);

    const modalContainer2 = document.createElement("div");
    modalContainer2.id = "jmpSettingsDialog";
    modalContainer2.className = "focuscontainer dialog dialog-fixedSize dialog-small formDialog opened";
    modalContainer2.setAttribute("role", "dialog");
    modalContainer2.setAttribute("aria-modal", "true");
    modalContainer2.setAttribute("aria-labelledby", "jmpSettingsTitle");
    modalContainer.appendChild(modalContainer2);

    const modalHeader = document.createElement("div");
    modalHeader.className = "formDialogHeader";
    modalContainer2.appendChild(modalHeader);

    // A back arrow, as on Jellyfin's own dialogs.
    const back = document.createElement("button");
    back.type = "button";
    back.className = "paper-icon-button-light btnCancel autoSize";
    back.setAttribute("aria-label", "Close");
    back.title = "Close";
    const backIcon = document.createElement("span");
    backIcon.className = "material-icons arrow_back";
    backIcon.setAttribute("aria-hidden", "true");
    back.appendChild(backIcon);
    back.addEventListener("click", () => close());
    modalHeader.appendChild(back);

    const title = document.createElement("h3");
    title.id = "jmpSettingsTitle";
    title.className = "formDialogHeaderTitle";
    title.textContent = "Client Settings";
    modalHeader.appendChild(title);

    const modalContents = document.createElement("div");
    modalContents.className = "formDialogContent smoothScrollY";
    modalContents.style.paddingTop = "2em";
    modalContents.style.marginBottom = "6.2em";
    modalContainer2.appendChild(modalContents);

    // The control of each setting, by section and key, so a value the app
    // sends back (every change is echoed) updates the control in place: a
    // rebuild would lose keyboard focus.
    const controls = {};
    const showValue = (section, key) => {
        const control = controls[section]?.[key];
        if (!control) return;
        const value = jmpInfo.settings[section][key];
        if (control.type === "checkbox") {
            if (control.checked !== !!value) control.checked = !!value;
        } else if (control.value !== String(value ?? "")) {
            control.value = value ?? "";
        }
    };

    const rebuildSection = {};
    for (const sectionOrder of jmpInfo.sections.sort((a, b) => a.order - b.order)) {
        const section = sectionOrder.key;
        const group = document.createElement("fieldset");
        group.className = "editItemMetadataForm editMetadataForm dialog-content-centered";
        group.style.border = 0;
        group.style.outline = 0;
        modalContents.appendChild(group);

        const createSection = () => {
            // Keep focus on the same setting when the section is rebuilt.
            const focusedKey = group.contains(document.activeElement)
                ? document.activeElement.dataset.settingKey : null;
            group.innerHTML = "";
            controls[section] = {};

            const values = jmpInfo.settings[section];
            const settings = jmpInfo.settingsDescriptions[section];

            const legend = document.createElement("legend");
            const legendHeader = document.createElement("h2");
            legendHeader.textContent = section;
            legendHeader.style.textTransform = "capitalize";
            legend.appendChild(legendHeader);
            if (section == "other") {
                const legendSubHeader = document.createElement("h4");
                legendSubHeader.textContent = "Use this section to input custom MPV configuration. These will override the above settings.";
                legend.appendChild(legendSubHeader);
            }
            group.appendChild(legend);

            for (const setting of settings) {
                const label = document.createElement("label");
                label.className = "inputContainer";
                label.style.marginBottom = "1.8em";
                label.style.display = "block";
                const name = setting.displayName ? setting.displayName : setting.key;
                const settingKey = `${section}.${setting.key}`;

                // Help is shown under the control, so it can be read without a
                // mouse, and is announced with it.
                let help = null;
                if (setting.help) {
                    help = document.createElement("div");
                    help.className = "fieldDescription settingHelp";
                    help.id = "jmpHelp-" + settingKey.replace(/[^A-Za-z0-9_-]/g, "_");
                    help.textContent = setting.help;
                }

                let control;
                if (setting.options) {
                    const safeValues = {};
                    control = document.createElement("select");
                    control.className = "emby-select-withcolor emby-select";
                    for (const option of setting.options) {
                        safeValues[String(option.value)] = option.value;
                        const opt = document.createElement("option");
                        opt.value = option.value;
                        opt.selected = option.value == values[setting.key];
                        let optionName = option.title;
                        const swTest = `${section}.${setting.key}.`;
                        const swTest2 = `${section}.`;
                        if (optionName.startsWith(swTest)) {
                            optionName = optionName.substring(swTest.length);
                        } else if (optionName.startsWith(swTest2)) {
                            optionName = optionName.substring(swTest2.length);
                        }
                        opt.appendChild(document.createTextNode(optionName));
                        control.appendChild(opt);
                    }
                    control.addEventListener("change", async (e) => {
                        jmpInfo.settings[section][setting.key] = safeValues[e.target.value];
                    });
                    const labelText = document.createElement("span");
                    labelText.className = "inputLabel";
                    labelText.textContent = name + ": ";
                    label.appendChild(labelText);
                    label.appendChild(control);
                } else if (setting.inputType === "textarea") {
                    control = document.createElement("textarea");
                    control.className = "emby-select-withcolor emby-select";
                    control.style = "resize: none;"
                    control.value = values[setting.key];
                    control.rows = 5;
                    control.addEventListener("change", e => {
                        jmpInfo.settings[section][setting.key] = e.target.value;
                    });
                    const labelText = document.createElement("span");
                    labelText.className = "inputLabel";
                    labelText.textContent = name + ": ";
                    label.appendChild(labelText);
                    label.appendChild(control);
                } else {
                    control = document.createElement("input");
                    control.type = "checkbox";
                    control.checked = values[setting.key];
                    control.addEventListener("change", e => {
                        jmpInfo.settings[section][setting.key] = e.target.checked;
                    });
                    label.appendChild(control);
                    label.appendChild(document.createTextNode(" " + name));
                }
                control.dataset.settingKey = settingKey;
                controls[section][setting.key] = control;
                if (help) {
                    control.setAttribute("aria-describedby", help.id);
                    label.appendChild(help);
                }

                group.appendChild(label);
            }

            if (focusedKey) {
                group.querySelector(`[data-setting-key="${CSS.escape(focusedKey)}"]`)?.focus();
            }
        };
        rebuildSection[section] = createSection;
        createSection();
    }

    // New descriptions (other options, a setting shown or hidden): rebuild.
    const onDescriptionsUpdate = (section) => {
        rebuildSection[section]?.();
    };
    // New values: show them in the existing controls.
    const onValuesUpdate = (section) => {
        for (const key of Object.keys(controls[section] || {})) {
            showValue(section, key);
        }
    };
    jmpInfo.settingsDescriptionsUpdate.push(onDescriptionsUpdate);
    jmpInfo.settingsUpdate.push(onValuesUpdate);

    const updates = createUpdatesSection();
    modalContents.appendChild(updates.element);

    if (jmpInfo.settings.main.userWebClient) {
        const group = document.createElement("fieldset");
        group.className = "editItemMetadataForm editMetadataForm dialog-content-centered";
        group.style.border = 0;
        group.style.outline = 0;
        modalContents.appendChild(group);
        const legend = document.createElement("legend");
        const legendHeader = document.createElement("h2");
        legendHeader.textContent = "Saved Server";
        legend.appendChild(legendHeader);
        const legendSubHeader = document.createElement("h4");
        legendSubHeader.textContent = (
            "The server you first connected to is your saved server. " +
            "It provides the web client for Jellyfin in the absence of a bundled one. " +
            "You can use this option to change it to another one. This does not sign you out."
        );
        legend.appendChild(legendSubHeader);
        group.appendChild(legend);

        const resetSavedServer = document.createElement("button");
        resetSavedServer.className = "raised button-cancel block btnCancel emby-button";
        resetSavedServer.textContent = "Reset Saved Server"
        resetSavedServer.style.marginLeft = "auto";
        resetSavedServer.style.marginRight = "auto";
        resetSavedServer.style.maxWidth = "50%";
        resetSavedServer.addEventListener("click", async () => {
            // Native code clears the saved server and loads the bundled server chooser:
            // a page from the server can't navigate to the app's qrc: pages itself.
            window.api.window.showServerSelection();
        });
        group.appendChild(resetSavedServer);
    }

    const closeContainer = document.createElement("div");
    closeContainer.className = "formDialogFooter";
    modalContents.appendChild(closeContainer);

    const closeButton = document.createElement("button");
    closeButton.className = "raised button-cancel block btnCancel formDialogFooterItem emby-button";
    closeButton.textContent = "Close"
    closeButton.addEventListener("click", () => close());
    closeContainer.appendChild(closeButton);

    // Escape (or a remote's Back) closes the dialog. Caught before Jellyfin's
    // own handlers, which would navigate back in the page behind it.
    const onKey = (e) => {
        if (e.key === "Escape" || e.key === "GoBack" || e.key === "BrowserBack") {
            e.preventDefault();
            e.stopImmediatePropagation();
            close();
        }
    };
    window.addEventListener("keydown", onKey, true);

    // Keyboard focus stays in the dialog: Tab from the last control goes to
    // the first, and Shift+Tab from the first to the last.
    modalContainer2.addEventListener("keydown", (e) => {
        if (e.key !== "Tab") return;
        const focusable = [...modalContainer2.querySelectorAll("button, select, textarea, input")]
            .filter((el) => !el.disabled && el.offsetParent !== null);
        if (!focusable.length) return;
        const first = focusable[0];
        const last = focusable[focusable.length - 1];
        if (e.shiftKey && document.activeElement === first) {
            e.preventDefault();
            last.focus();
        } else if (!e.shiftKey && document.activeElement === last) {
            e.preventDefault();
            first.focus();
        }
    });

    function close() {
        if (settingsModalOpen !== modalContainer2) return;
        settingsModalOpen = null;
        window.removeEventListener("keydown", onKey, true);
        for (const [list, handler] of [[jmpInfo.settingsDescriptionsUpdate, onDescriptionsUpdate],
                                       [jmpInfo.settingsUpdate, onValuesUpdate]]) {
            const index = list.indexOf(handler);
            if (index >= 0) list.splice(index, 1);
        }
        updates.dispose();
        modalContainer.remove();
        if (opener && document.contains(opener) && typeof opener.focus === "function") {
            opener.focus();
        }
    }

    settingsModalOpen = modalContainer2;
    modalContainer2.tabIndex = -1;
    const firstControl = modalContents.querySelector("select, textarea, input, button");
    (firstControl || modalContainer2).focus();
}

// The Updates section of Client Settings: this build's version, a check for a
// newer release and, where the app can update itself (an installed Windows
// build), download and install. The native side does the work and asks before
// installing; this only shows its state. Returns { element, dispose }: dispose()
// disconnects it from the app when the dialog closes.
function createUpdatesSection() {
    const system = window.api.system;
    const group = document.createElement("fieldset");
    group.className = "editItemMetadataForm editMetadataForm dialog-content-centered";
    group.style.border = 0;
    group.style.outline = 0;

    const legend = document.createElement("legend");
    const legendHeader = document.createElement("h2");
    legendHeader.textContent = "Updates";
    legend.appendChild(legendHeader);
    group.appendChild(legend);

    const versionLine = document.createElement("div");
    versionLine.className = "fieldDescription";
    versionLine.style.marginBottom = "0.6em";
    versionLine.textContent = "Version " + jmpInfo.version;
    group.appendChild(versionLine);

    const statusLine = document.createElement("div");
    statusLine.className = "fieldDescription";
    statusLine.style.marginBottom = "1em";
    statusLine.setAttribute("role", "status");
    statusLine.setAttribute("aria-live", "polite");
    group.appendChild(statusLine);

    const buttons = document.createElement("div");
    buttons.style.display = "flex";
    buttons.style.flexWrap = "wrap";
    buttons.style.gap = "0.6em";
    group.appendChild(buttons);

    const makeButton = (text, onClick) => {
        const button = document.createElement("button");
        button.className = "raised button-cancel emby-button";
        button.style.margin = "0";
        button.textContent = text;
        button.addEventListener("click", onClick);
        buttons.appendChild(button);
        return button;
    };
    const checkButton = makeButton("Check for updates", () => system.checkForUpdatesNow());
    const installButton = makeButton("Download and install", () => system.installUpdate());
    const cancelButton = makeButton("Cancel", () => system.cancelUpdate());
    // Nothing to press until the app has said what it can do.
    for (const button of [checkButton, installButton, cancelButton]) setShown(button, false);

    let status = null;
    let progressText = "";
    let disposed = false;
    const megabytes = (bytes) => (bytes / 1048576).toFixed(0);

    const render = () => {
        if (!status) return;
        versionLine.textContent = "Version " + status.currentVersion;
        const state = status.state;
        const latest = status.latestVersion;
        const busy = ["checking", "downloading", "verifying", "installing"].includes(state);
        let text;
        switch (state) {
            case "checking": text = "Checking for updates…"; break;
            case "available":
                text = `Version ${latest} is available.` +
                    (status.canInstall ? "" : " Download it from the release page.");
                break;
            case "upToDate": text = "You have the newest version."; break;
            case "checkFailed": text = "Could not check for updates: " + status.message; break;
            case "downloading": text = `Downloading version ${latest}…` + progressText; break;
            case "verifying": text = "Checking the download…"; break;
            case "downloaded": text = `Version ${latest} is downloaded and ready to install.`; break;
            case "installing": text = "Installing. Jellyfin Desktop closes and opens again when the update is done."; break;
            case "failed": text = "The update failed: " + status.message; break;
            case "cancelled": text = "Download cancelled."; break;
            case "unavailable": text = status.message || "This build does not check for updates."; break;
            default:
                text = status.newer ? `Version ${latest} is available.` : "Not checked yet.";
                break;
        }
        // Progress changes the text several times a second: only touch it
        // when it changes, so screen readers aren't flooded.
        if (statusLine.textContent !== text) statusLine.textContent = text;

        setShown(checkButton, status.checkAvailable && !busy);
        setShown(installButton, status.newer && !busy);
        installButton.textContent = !status.canInstall
            ? "Open release page"
            : (state === "downloaded" ? "Install update" : "Download and install");
        setShown(cancelButton, state === "downloading");
    };

    const onStatus = (newStatus) => {
        if (newStatus.state !== "downloading") progressText = "";
        status = newStatus;
        render();
    };
    const onProgress = (received, total) => {
        progressText = total > 0
            ? ` ${megabytes(received)} of ${megabytes(total)} MB`
            : ` ${megabytes(received)} MB`;
        render();
    };
    system.updateStatusChanged.connect(onStatus);
    system.updateDownloadProgress.connect(onProgress);
    system.updateStatus((initial) => {
        if (!status && !disposed) {
            status = initial;
            render();
        }
    });
    const dispose = () => {
        disposed = true;
        system.updateStatusChanged.disconnect(onStatus);
        system.updateDownloadProgress.disconnect(onProgress);
    };
    return { element: group, dispose };
}

let lastFullscreenState = window.jmpInfo.settings.main.fullscreen;

window.jmpInfo.settingsUpdate.push(function(section) {
    if (section === 'main') {
        const currentFullscreenState = window.jmpInfo.settings.main.fullscreen;
        if (currentFullscreenState !== lastFullscreenState) {
            lastFullscreenState = currentFullscreenState;

            // The input plugin tells the current player (fullscreenchange).
            if (window.api && window.api.player) {
                window.api.player.notifyFullscreenChange(currentFullscreenState);
            }
        }
    }
});
