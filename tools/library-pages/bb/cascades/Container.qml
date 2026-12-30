import QtQuick 2.9
Control {
    id: box
    property var layout
    property real leftPadding
    property real rightPadding
    property real topPadding
    property real bottomPadding
    property Item gone: Item {}
    function removeAll() { while (children.length) children[0].parent = gone; }
    function add(c) { c.parent = box; }
    function count() { return children.length; }
    function at(i) { return children[i]; }
}
