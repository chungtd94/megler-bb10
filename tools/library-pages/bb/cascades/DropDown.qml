// A drop-down list: the option that was selected last is its value, and it says so at once (selectedValueChanged), whether a finger chose it, a script or a binding.
import QtQuick 2.9
Control {
    id: dd
    property string title
    property bool expanded
    property alias options: holder.data
    property var selectedOption: null
    property int selectedIndex: -1
    property var selectedValue
    function count() { return holder.children.length; }
    function at(i) { return holder.children[i]; }
    function indexOf(o) {
        for (var i = 0; i < holder.children.length; i++) if (holder.children[i] === o) return i;
        return -1;
    }
    function add(o) {
        o.parent = holder;
        told(o);
    }
    property Item gone: Item {}
    function removeAll() {
        while (holder.children.length) holder.children[0].parent = gone;
        choose(null);
    }
    function told(o) {
        if (o.selected) choose(o);
        else if (selectedOption === o) choose(null);
    }
    function choose(o) {
        if (selectedOption === o) return;
        selectedOption = o;
        selectedIndex = o ? indexOf(o) : -1;
        selectedValue = o ? o.value : undefined;
    }
    onSelectedIndexChanged: if (selectedIndex >= 0) choose(at(selectedIndex))
    Item { id: holder; property var owner: dd }
}
