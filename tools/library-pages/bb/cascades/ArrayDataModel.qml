import QtQuick 2.9
QtObject {
    property var rows: []
    function clear() { rows = []; }
    function append(r) { rows = rows.concat(r); }
    function data(path) { return rows[path[0]]; }
    function size() { return rows.length; }
}
