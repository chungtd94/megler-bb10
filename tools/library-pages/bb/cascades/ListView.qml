import QtQuick 2.9
Control {
    property var dataModel
    property list<QtObject> listItemComponents
    signal triggered(var indexPath)
}
