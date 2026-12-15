function Component()
{}

Component.prototype.createOperations = function()
{
    component.createOperations();
    component.addOperation("CreateShortcut",
        "@TargetDir@/bin/briefutil.exe", "@StartMenuDir@/briefutil.lnk",
        "workingDirectory=@TargetDir@/bin");
}
