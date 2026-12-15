import QtQuick 2.15
import QtQuick.Controls 2.12
import QtQuick.Layouts 1.12
import QtQuick.Window 2.15
import QtQuick.Dialogs

Window {
    id: editorWin

    readonly property int contentMargin: 15
    readonly property int minimumContentHeight: 480
    readonly property int availableContentHeight: {
        const screenHeight = Screen.desktopAvailableHeight > 0
            ? Math.min(Screen.desktopAvailableHeight, Screen.height)
            : Screen.height
        return screenHeight > 0
            ? Math.max(minimumContentHeight, screenHeight - 40)
            : 100000
    }
    readonly property int contentDrivenHeight: Math.ceil(Math.min(
        Math.max(contentColumn.implicitHeight + contentMargin * 2, minimumContentHeight),
        availableContentHeight))

    width: 680
    height: contentDrivenHeight
    minimumHeight: minimumContentHeight
    maximumHeight: availableContentHeight
    title: profileId.trim().length > 0 ? "Sender Profile: " + profileId : "Sender Profile"

    required property var proxyObj
    required property bool darkMode
    property int profileIndex: -1

    signal windowClosed()

    property bool _initialized: false
    property bool dirty: false
    property bool saveFailed: false
    property var loadedProfile: ({})
    property string loadedDirectory: ""
    property var profileNames: []

    property color textColor:      darkMode ? "#ffffff" : "#000000"
    property color dimTextColor:   darkMode ? "#cccccc" : "#333333"
    property color fieldBg:        darkMode ? "#1e1e1e" : "#ffffff"
    property color fieldBorder:    darkMode ? "#555555" : "#c0c0c0"
    property color buttonBg:       darkMode ? "#3d3d3d" : "#e0e0e0"
    property color buttonPressed:  darkMode ? "#505050" : "#c0c0c0"
    property color invalidFieldBg: darkMode ? "#3d2020" : "#ffcccc"

    property string profileId: ""
    property string profileStyle: "simple"
    property string senderLines: ""
    property string email: ""
    property string profileLanguage: "en"
    property string returnAddressLine: ""
    property string closingPhrase: ""
    property string signerName: ""
    property string signerTitle: ""
    property string signatureImage: ""
    property string logoImage: ""
    property string topRuleColor: "#C8C8C8"
    property string footerLines: ""

    readonly property bool isCommercial: profileStyle === "commercial"
    readonly property bool profileIdDuplicate: profileNameInUse(profileId.trim())
    readonly property bool profileIdOk: profileId.trim().length > 0 && !profileIdDuplicate
    readonly property string profileIdErrorText: profileId.trim().length === 0
        ? "Display name is required."
        : (profileIdDuplicate ? "Another sender profile already uses this display name." : "")
    property bool signatureImageOk: true
    property bool logoImageOk: true
    readonly property bool topRuleColorOk: proxyObj ? proxyObj.validate_hex_color(topRuleColor) : true
    readonly property bool profileCanSave: profileIdOk && signatureImageOk
        && (!isCommercial || (logoImageOk && topRuleColorOk))

    color: darkMode ? "#2d2d2d" : "#eeeeee"

    onDarkModeChanged: {
        if (proxyObj) {
            proxyObj.set_window_dark_mode(editorWin, darkMode)
        }
    }

    function validateImages() {
        signatureImageOk = proxyObj.validate_profile_image_name(signatureImage)
        logoImageOk = proxyObj.validate_profile_image_name(logoImage)
    }

    onSignatureImageChanged: validateImages()
    onLogoImageChanged: validateImages()
    onProfileCanSaveChanged: {
        if (_initialized && dirty && !saveFailed && profileCanSave) {
            saveTimer.restart()
        }
    }

    function canLeaveProfile() {
        return !saveFailed && (!profileCanSave || saveProfile())
    }

    function switchToProfile(index) {
        if (profileIndex === index) {
            return
        }
        if (canLeaveProfile()) {
            loadProfile(index)
        }
        else {
            refreshProfileList()
        }
    }

    onClosing: function(event) {
        if (!canLeaveProfile()) {
            event.accepted = false
            return
        }
        windowClosed()
    }

    Component.onCompleted: {
        proxyObj.set_window_dark_mode(editorWin, darkMode)
        loadProfile(profileIndex)
    }

    Connections {
        target: editorWin.proxyObj
        function onSender_templates_changed() {
            if (!editorWin._initialized) {
                return
            }

            // Preserve pending keystrokes when the same file just moved rows.
            // A replacement at the same row must instead supply fresh fields.
            let index = -1
            if (editorWin.loadedDirectory === editorWin.proxyObj.get_template_dir()) {
                if (editorWin.profileIndex < 0) {
                    editorWin.refreshProfileList()
                    return
                }
                index = editorWin.proxyObj.sender_profile_index(editorWin.loadedProfile)
                if (index >= 0 && editorWin.proxyObj.get_sender_profile(index).sourceSha256
                        === editorWin.loadedProfile.sourceSha256) {
                    editorWin.profileIndex = index
                    editorWin.refreshProfileList()
                    return
                }
            }

            if (editorWin.dirty) {
                editorWin.keepDraft()
                return
            }
            if (index < 0) {
                const lastIndex = editorWin.proxyObj.get_sender_templates().length - 1
                index = Math.min(Math.max(0, editorWin.profileIndex), lastIndex)
            }
            editorWin.loadProfile(index)
        }
    }

    // Keep unsaved fields visible without letting the next timer or Remove
    // action target the file that replaced the one we were editing.
    function keepDraft() {
        saveTimer.stop()
        saveFailed = true
        profileIndex = -1
        loadedDirectory = proxyObj.get_template_dir()
        loadedProfile = ({})
        refreshProfileList()
    }

    function refreshProfileList() {
        const templates = proxyObj.get_sender_templates()
        const items = []
        for (let i = 0; i < templates.length; i++) {
            items.push(templates[i])
        }
        profileNames = items
        // A draft belongs to this editor until its first successful save.
        profileCombo.model = profileIndex < 0 ? items.concat(["(new profile)"]) : items
        profileCombo.currentIndex = profileIndex < 0 ? items.length : profileIndex
        validateImages()
    }

    function loadProfile(index) {
        _initialized = false
        saveTimer.stop()
        dirty = false
        saveFailed = false
        profileIndex = index
        loadedDirectory = proxyObj.get_template_dir()
        loadedProfile = proxyObj.get_sender_profile(index)
        refreshProfileList()
        const profile = loadedProfile
        profileId = profile.id || ""
        profileStyle = profile.style || "simple"
        senderLines = profile.senderLines || ""
        email = profile.email || ""
        profileLanguage = profile.language || "en"
        returnAddressLine = profile.returnAddressLine || ""
        closingPhrase = profile.closingPhrase || ""
        signerName = profile.signerName || ""
        signerTitle = profile.signerTitle || ""
        signatureImage = profile.signatureImage || ""
        logoImage = profile.logoImage || ""
        topRuleColor = profile.topRuleColor || "#C8C8C8"
        footerLines = profile.footerLines || ""

        if (idField) {
            idField.text = profileId
        }
        if (styleCombo) {
            styleCombo.currentIndex = profileStyle === "commercial" ? 1 : 0
        }
        if (emailField) {
            emailField.text = email
        }
        if (languageCombo) {
            languageCombo.currentIndex = profileLanguage === "de" ? 1 : 0
        }
        if (closingPhraseField) {
            closingPhraseField.text = closingPhrase
        }
        if (signerNameField) {
            signerNameField.text = signerName
        }
        if (topRuleColorField) {
            topRuleColorField.text = topRuleColor
        }
        if (senderLinesArea) {
            senderLinesArea.text = senderLines
        }
        if (returnAddressArea) {
            returnAddressArea.text = returnAddressLine
        }
        if (signatureImageField) {
            signatureImageField.text = signatureImage
        }
        if (logoImageField) {
            logoImageField.text = logoImage
        }
        if (signerTitleField) {
            signerTitleField.text = signerTitle
        }
        if (footerLinesArea) {
            footerLinesArea.text = footerLines
        }

        _initialized = true
    }

    function scheduleSave() {
        if (!_initialized) {
            return
        }
        dirty = true
        saveFailed = false
        saveTimer.restart()
    }

    function profileNameInUse(name) {
        for (let i = 0; i < profileNames.length; i++) {
            if (i !== profileIndex && profileNames[i] === name) {
                return true
            }
        }
        return false
    }

    function saveProfile() {
        saveTimer.stop()
        if (!dirty) {
            return true
        }
        if (!_initialized || saveFailed || !profileCanSave) {
            return false
        }

        // The proxy announces a successful create or rename synchronously.
        // Adopt that new identity before handling later watcher notifications.
        _initialized = false
        const index = proxyObj.save_sender_profile(loadedProfile, {
            id: profileId,
            style: profileStyle,
            senderLines: senderLines,
            email: email,
            language: profileLanguage,
            returnAddressLine: returnAddressLine,
            closingPhrase: closingPhrase,
            signerName: signerName,
            signerTitle: signerTitle,
            signatureImage: signatureImage,
            logoImage: logoImage,
            topRuleColor: topRuleColor,
            footerLines: footerLines
        })
        if (index < 0) {
            _initialized = true
            keepDraft()
            console.warn("Failed to save sender profile")
            return false
        }
        const previousId = loadedProfile.id
        profileIndex = index
        loadedProfile = proxyObj.get_sender_profile(index)
        dirty = false
        if (loadedProfile.id !== previousId) {
            refreshProfileList()
        }
        _initialized = true
        return true
    }

    Timer {
        id: saveTimer
        interval: 250
        repeat: false
        onTriggered: editorWin.saveProfile()
    }

    FileDialog {
        id: imageDialog
        title: "Import PNG into template directory"
        nameFilters: ["PNG files (*.png)"]
        property string targetField: ""
        onAccepted: {
            if (!editorWin.proxyObj) {
                return
            }
            var imported = editorWin.proxyObj.import_template_image(selectedFile)
            if (imported.length === 0) {
                return
            }

            if (targetField === "signature") {
                editorWin.signatureImage = imported
                if (signatureImageField) {
                    signatureImageField.text = imported
                }
            }
            else
            if (targetField === "logo") {
                editorWin.logoImage = imported
                if (logoImageField) {
                    logoImageField.text = imported
                }
            }
            editorWin.validateImages()
            editorWin.scheduleSave()
        }
    }

    component StyledTextField: TextField {
        id: styledField
        property bool valid: true
        property string errorText: ""
        hoverEnabled: true
        selectByMouse: true
        color: editorWin.textColor
        ToolTip.visible: !valid && hovered && errorText.length > 0
        ToolTip.text: errorText
        background: Rectangle {
            color: styledField.valid ? editorWin.fieldBg : editorWin.invalidFieldBg
            border.width: 1
            border.color: editorWin.fieldBorder
            Behavior on color { ColorAnimation { duration: 150 } }
        }
    }

    component StyledTextArea: TextArea {
        id: styledArea
        property bool valid: true
        property string errorText: ""
        hoverEnabled: true
        selectByMouse: true
        selectByKeyboard: true
        wrapMode: TextEdit.Wrap
        color: editorWin.textColor
        ToolTip.visible: !valid && hovered && errorText.length > 0
        ToolTip.text: errorText
        background: Rectangle {
            color: styledArea.valid ? editorWin.fieldBg : editorWin.invalidFieldBg
            border.width: 1
            border.color: editorWin.fieldBorder
            Behavior on color { ColorAnimation { duration: 150 } }
        }
    }

    component BrowseButton: Button {
        id: browseBtn
        Layout.preferredWidth: 28
        Layout.preferredHeight: 28
        background: Rectangle {
            color: browseBtn.pressed ? editorWin.buttonPressed : editorWin.buttonBg
            border.width: 1
            border.color: editorWin.fieldBorder
            radius: 2
        }
        contentItem: Text {
            text: "\uD83D\uDCC1"
            font.pixelSize: 14
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
        }
    }

    component ActionButton: Button {
        id: actionBtn
        Layout.preferredWidth: 92
        Layout.preferredHeight: idField.implicitHeight
        background: Rectangle {
            color: actionBtn.pressed ? editorWin.buttonPressed : editorWin.buttonBg
            border.width: 1
            border.color: editorWin.fieldBorder
            radius: 2
            opacity: actionBtn.enabled ? 1.0 : 0.6
        }
        contentItem: Text {
            text: actionBtn.text
            color: editorWin.textColor
            horizontalAlignment: Text.AlignHCenter
            verticalAlignment: Text.AlignVCenter
            elide: Text.ElideRight
            leftPadding: 8
            rightPadding: 8
        }
    }

    ScrollView {
        id: editorScroll
        anchors.fill: parent
        anchors.margins: editorWin.contentMargin
        clip: true
        rightPadding: 14
        contentWidth: availableWidth
        ScrollBar.horizontal.policy: ScrollBar.AlwaysOff
        ScrollBar.vertical.policy: ScrollBar.AsNeeded

        Item {
            width: editorScroll.availableWidth
            implicitWidth: editorScroll.availableWidth
            implicitHeight: contentColumn.implicitHeight

            ColumnLayout {
                id: contentColumn
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.top: parent.top
                spacing: 8

                Label {
                    text: "Sender profile"
                    font.bold: true
                    color: editorWin.textColor
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    StyledComboBox {
                        id: profileCombo
                        darkMode: editorWin.darkMode
                        fieldBg: editorWin.fieldBg
                        fieldBorder: editorWin.fieldBorder
                        textColor: editorWin.textColor
                        backgroundImplicitHeight: 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: idField.implicitHeight
                        model: []
                        onActivated: function(index) {
                            if (index < editorWin.profileNames.length) {
                                editorWin.switchToProfile(index)
                            }
                        }
                    }

                    ActionButton {
                        id: newProfileBtn
                        text: "New"
                        onClicked: {
                            if (editorWin.canLeaveProfile()) {
                                editorWin.loadProfile(-1)
                            }
                        }
                    }

                    ActionButton {
                        text: "Clone"
                        enabled: editorWin.profileCanSave
                        onClicked: {
                            if (editorWin.saveProfile()) {
                                const index = editorWin.proxyObj.clone_sender_profile(editorWin.loadedProfile)
                                if (index >= 0) {
                                    editorWin.loadProfile(index)
                                }
                            }
                        }
                    }

                    ActionButton {
                        text: "Remove"
                        enabled: editorWin.dirty || editorWin.profileNames.length > 0
                        onClicked: {
                            const index = editorWin.profileIndex
                            if (index < 0) {
                                editorWin.loadProfile(editorWin.profileNames.length - 1)
                                return
                            }
                            saveTimer.stop()
                            editorWin._initialized = false
                            const removed = editorWin.proxyObj.delete_sender_profile(editorWin.loadedProfile)
                            editorWin._initialized = true
                            if (removed) {
                                const lastIndex = editorWin.proxyObj.get_sender_templates().length - 1
                                editorWin.loadProfile(Math.min(index, lastIndex))
                            }
                            else
                            if (editorWin.dirty) {
                                editorWin.keepDraft()
                            }
                        }
                    }
                }

                Label {
                    text: "Changes are written directly to the selected profile JSON. Imported PNG files are copied into the template directory."
                    wrapMode: Text.WordWrap
                    color: editorWin.dimTextColor
                    Layout.fillWidth: true
                }

                Item { Layout.preferredHeight: 4 }

                Label {
                    text: "General"
                    font.bold: true
                    color: editorWin.textColor
                }

                GridLayout {
                    columns: 2
                    columnSpacing: 10
                    rowSpacing: 8
                    Layout.fillWidth: true

                    Label { text: "Display name"; color: editorWin.dimTextColor }
                    StyledTextField {
                        id: idField
                        Layout.fillWidth: true
                        valid: editorWin.profileIdOk
                        errorText: editorWin.profileIdErrorText
                        text: editorWin.profileId
                        onTextChanged: {
                            editorWin.profileId = text
                            editorWin.scheduleSave()
                        }
                    }

                    Label { text: "Style"; color: editorWin.dimTextColor }
                    StyledComboBox {
                        id: styleCombo
                        darkMode: editorWin.darkMode
                        fieldBg: editorWin.fieldBg
                        fieldBorder: editorWin.fieldBorder
                        textColor: editorWin.textColor
                        backgroundImplicitHeight: 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: idField.implicitHeight
                        model: ["simple", "commercial"]
                        currentIndex: editorWin.profileStyle === "commercial" ? 1 : 0
                        onActivated: {
                            editorWin.profileStyle = currentIndex === 1 ? "commercial" : "simple"
                            editorWin.scheduleSave()
                        }
                    }

                    Label { text: "Email"; color: editorWin.dimTextColor }
                    StyledTextField {
                        id: emailField
                        Layout.fillWidth: true
                        text: editorWin.email
                        onTextChanged: {
                            editorWin.email = text
                            editorWin.scheduleSave()
                        }
                    }

                    Label { text: "Language"; color: editorWin.dimTextColor }
                    StyledComboBox {
                        id: languageCombo
                        darkMode: editorWin.darkMode
                        fieldBg: editorWin.fieldBg
                        fieldBorder: editorWin.fieldBorder
                        textColor: editorWin.textColor
                        backgroundImplicitHeight: 0
                        Layout.fillWidth: true
                        Layout.preferredHeight: idField.implicitHeight
                        model: ["English", "German"]
                        currentIndex: editorWin.profileLanguage === "de" ? 1 : 0
                        onActivated: {
                            editorWin.profileLanguage = currentIndex === 1 ? "de" : "en"
                            editorWin.scheduleSave()
                        }
                    }

                    Label { text: "Closing phrase"; color: editorWin.dimTextColor }
                    StyledTextField {
                        id: closingPhraseField
                        Layout.fillWidth: true
                        text: editorWin.closingPhrase
                        placeholderText: editorWin.profileLanguage === "de"
                            ? "Defaults to \"Mit freundlichen Grüßen\""
                            : "Defaults to \"Sincerely,\""
                        onTextChanged: {
                            editorWin.closingPhrase = text
                            editorWin.scheduleSave()
                        }
                    }

                    Label { text: "Signer name"; color: editorWin.dimTextColor }
                    StyledTextField {
                        id: signerNameField
                        Layout.fillWidth: true
                        text: editorWin.signerName
                        onTextChanged: {
                            editorWin.signerName = text
                            editorWin.scheduleSave()
                        }
                    }

                    Label {
                        text: "Top rule color"
                        color: editorWin.dimTextColor
                        visible: editorWin.isCommercial
                    }
                    StyledTextField {
                        id: topRuleColorField
                        Layout.fillWidth: true
                        visible: editorWin.isCommercial
                        valid: editorWin.topRuleColorOk
                        errorText: "Use a color in #RRGGBB format."
                        text: editorWin.topRuleColor
                        placeholderText: "#C8C8C8"
                        onTextChanged: {
                            editorWin.topRuleColor = text
                            editorWin.scheduleSave()
                        }
                    }
                }

                Label {
                    text: "Sender lines"
                    font.bold: true
                    color: editorWin.textColor
                }
                StyledTextArea {
                    id: senderLinesArea
                    Layout.fillWidth: true
                    Layout.preferredHeight: 100
                    text: editorWin.senderLines
                    placeholderText: "One line per row"
                    onTextChanged: {
                        editorWin.senderLines = text
                        editorWin.scheduleSave()
                    }
                }

                Label {
                    text: "Return address line"
                    font.bold: true
                    color: editorWin.textColor
                }
                StyledTextArea {
                    id: returnAddressArea
                    Layout.fillWidth: true
                    Layout.preferredHeight: 70
                    text: editorWin.returnAddressLine
                    placeholderText: "Shown above the recipient block"
                    onTextChanged: {
                        editorWin.returnAddressLine = text
                        editorWin.scheduleSave()
                    }
                }

                Label {
                    text: "Images"
                    font.bold: true
                    color: editorWin.textColor
                }

                GridLayout {
                    columns: 3
                    columnSpacing: 8
                    rowSpacing: 8
                    Layout.fillWidth: true

                    Label { text: "Signature"; color: editorWin.dimTextColor }
                    StyledTextField {
                        id: signatureImageField
                        Layout.fillWidth: true
                        valid: editorWin.signatureImageOk
                        errorText: "Use an existing PNG filename in the template directory, or leave this empty."
                        text: editorWin.signatureImage
                        placeholderText: "relative PNG filename"
                        onTextChanged: {
                            editorWin.signatureImage = text
                            editorWin.scheduleSave()
                        }
                    }
                    BrowseButton {
                        onClicked: {
                            imageDialog.targetField = "signature"
                            imageDialog.open()
                        }
                    }

                    Label {
                        text: "Logo"
                        color: editorWin.dimTextColor
                        visible: editorWin.isCommercial
                    }
                    StyledTextField {
                        id: logoImageField
                        Layout.fillWidth: true
                        visible: editorWin.isCommercial
                        valid: editorWin.logoImageOk
                        errorText: "Use an existing PNG filename in the template directory, or leave this empty."
                        text: editorWin.logoImage
                        placeholderText: "relative PNG filename"
                        onTextChanged: {
                            editorWin.logoImage = text
                            editorWin.scheduleSave()
                        }
                    }
                    BrowseButton {
                        visible: editorWin.isCommercial
                        onClicked: {
                            imageDialog.targetField = "logo"
                            imageDialog.open()
                        }
                    }
                }

                Label {
                    text: "Commercial footer"
                    font.bold: true
                    color: editorWin.textColor
                    visible: editorWin.isCommercial
                }
                StyledTextField {
                    id: signerTitleField
                    Layout.fillWidth: true
                    visible: editorWin.isCommercial
                    text: editorWin.signerTitle
                    placeholderText: "Signer title"
                    onTextChanged: {
                        editorWin.signerTitle = text
                        editorWin.scheduleSave()
                    }
                }
                StyledTextArea {
                    id: footerLinesArea
                    Layout.fillWidth: true
                    Layout.preferredHeight: 110
                    visible: editorWin.isCommercial
                    text: editorWin.footerLines
                    placeholderText: "One footer line per row"
                    onTextChanged: {
                        editorWin.footerLines = text
                        editorWin.scheduleSave()
                    }
                }
            }
        }
    }
}
