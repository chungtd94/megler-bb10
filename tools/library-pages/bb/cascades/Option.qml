// An option of a drop-down list: told to its list as its `selected` changes, which is during its page's making too.
import QtQuick 2.9
Item {
    property string text
    property string description
    property string imageSource
    property var value
    property bool selected: false
    onSelectedChanged: if (parent && parent.owner) parent.owner.told(this)
}
