// What the stand-in for the library holds. (Not a property of its: a binding that asks the library for a setting is not asked again when that changes.)
.pragma library
var stored = {}, defaults = {}, writes = [];
