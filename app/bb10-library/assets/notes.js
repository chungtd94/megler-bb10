// A release's text, as GitHub has it, for a dialog: the part in the user's language, without the marks of Markdown.
.pragma library

// The notes are in English first; another language's part begins at a heading of its own ("### По-русски"), after a line of dashes, and goes on to the next such line.
var HEADINGS = { ru: /^#+ +по-русски *$/i };

function plain(text, language, most) {
    var parts = String(text || "").replace(/\r/g, "").split(/\n-{3,} *\n/), k, i, out = [], lines, line, part = parts[0];
    var heading = HEADINGS[language];
    for (k = 1; heading && k < parts.length; k++)
        if (heading.test(parts[k].replace(/^\s+/, "").split("\n")[0])) part = parts[k].replace(/^\s*[^\n]*\n/, "");
    lines = part.split("\n");
    for (i = 0; i < lines.length; i++) {
        line = lines[i].replace(/\s+$/, "");
        // (The first heading names the version, as the dialog does.)
        if (!out.length && /^## +Megler [\d.]+/.test(line)) continue;
        line = line.replace(/^#+ +(.*)$/, function (all, title) { return title.toUpperCase(); }).replace(/^(\s*)[-*] +/, "$1\u2022 ");
        line = line.replace(/!?\[([^\]]*)\]\([^)]*\)/g, "$1").replace(/\*\*([^*]+)\*\*/g, "$1").replace(/`([^`]+)`/g, "$1");
        if (line || (out.length && out[out.length - 1])) out.push(line);
    }
    text = out.join("\n").replace(/\s+$/, "");
    if (!most || text.length <= most) return text;
    // Cut where a line ends, or a word.
    k = text.lastIndexOf("\n", most);
    if (k < most / 2) k = text.lastIndexOf(" ", most);
    return text.substring(0, k > 0 ? k : most).replace(/\s+$/, "") + "\n\u2026";
}
