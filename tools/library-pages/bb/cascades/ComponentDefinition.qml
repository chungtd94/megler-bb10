import QtQuick 2.9
QtObject {
    default property Component content
    property string source
    property string from: pagesFolder
    function createObject() {
        if (!source) return content.createObject(null);
        var c = Qt.createComponent(from + source);
        if (c.status != Component.Ready) { console.log("FAIL " + source + ": " + c.errorString()); return null; }
        return c.createObject(null);
    }
}
