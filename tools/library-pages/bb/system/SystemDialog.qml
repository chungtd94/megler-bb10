import QtQuick 2.9
QtObject {
    property string title
    property string body
    property SystemButton confirmButton: SystemButton {}
    property SystemButton cancelButton: SystemButton {}
    property var defaultButton
    signal finished(var value)
    function show() {}
}
