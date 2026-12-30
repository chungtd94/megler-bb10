import QtQuick 2.9
QtObject {
    property var type
    property string title
    property var mode
    property var filter
    property var directories
    signal fileSelected(var selectedFiles)
    function open() {}
}
