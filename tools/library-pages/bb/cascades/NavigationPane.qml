import QtQuick 2.9
Control {
    property var pushed: []
    signal popTransitionEnded(var page)
    function push(p) { pushed.push(p); }
    // (The first page is the pane's own.)
    function count() { return pushed.length + 1; }
    function at(i) { return pushed[i - 1]; }
    function remove(p) { pushed.splice(pushed.indexOf(p), 1); }
}
