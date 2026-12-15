function Controller()
{
    if (!installer.isInstaller() || installer.isCommandLineInstance()) {
        return;
    }

    // The sole component is mandatory and ships notices without a license prompt.
    installer.setDefaultPageVisible(QInstaller.ComponentSelection, false);
    installer.setDefaultPageVisible(QInstaller.LicenseCheck, false);
    installer.setDefaultPageVisible(QInstaller.StartMenuSelection, false);

    // The skipped Start Menu page normally expands the configured folder name.
    var programs = installer.value("AllUsers") === "true"
        ? "AllUsersStartMenuProgramsPath" : "UserStartMenuProgramsPath";
    installer.setValue("StartMenuDir", installer.value(programs) + "/" + installer.value("StartMenuDir"));
}

Controller.prototype.IntroductionPageCallback = function()
{
    if (!installer.isInstaller()) {
        return;
    }

    var welcome = gui.pageWidgetByObjectName("IntroductionPage").MessageLabel;
    welcome.styleSheet = "padding-top: 20px; font-size: 14pt; font-weight: 600; qproperty-indent: 0;";
}
