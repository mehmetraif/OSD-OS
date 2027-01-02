#!/usr/bin/env python3
"""Every Text in the app's QML says how its text is read.

A Text whose textFormat is left out guesses (Text.AutoText): a title with
something like a tag in it is read as HTML, which draws what the title says it
should, fetches the pictures it names from whatever address it gives and, read
in full, takes a while to lay out. Titles, descriptions, file names and a
server's words all come from elsewhere, and every label stands beside one, so
each Text names its format: Text.PlainText, or another where the app itself
wrote the text.

    qml_text_test.py <repository>
"""
import pathlib
import re
import sys


def code(text):
    """The file with its comments and strings blanked, each place kept."""
    def blank(match):
        return re.sub(r"[^\n]", " ", match.group(0))
    return re.sub(r'"(?:\\.|[^"\\\n])*"|\'(?:\\.|[^\'\\\n])*\'|`(?:\\.|[^`\\])*`|//[^\n]*|/\*.*?\*/',
                  blank, text, flags=re.S)


def body(text, start):
    """What the braces opening at start hold themselves, not what the items
    inside them do."""
    depth, own = 0, []
    for char in text[start:]:
        if char == "{":
            depth += 1
        elif char == "}":
            depth -= 1
            if depth == 0:
                break
        elif depth == 1:
            own.append(char)
    return "".join(own)


def unnamed(text):
    """The lines of the Texts that name no format."""
    text = code(text)
    return [text.count("\n", 0, match.start()) + 1
            for match in re.finditer(r"(?<![\w.])(?:Text|Label)\s*\{", text)
            if not re.search(r"(?:^|[\s;])textFormat\s*:", body(text, match.end() - 1))]


def main(repository):
    # The test itself: one named, one not, one whose child names it alone.
    sample = 'Item {\n Text { text: "a {"; textFormat: Text.PlainText }\n Text {\n  text: b // textFormat: x\n' \
             ' }\n Text { Item { textFormat: 1 } }\n component T: Text { id: t\n  textFormat: Text.PlainText }\n}'
    if unnamed(sample) != [3, 6]:
        print(f"FAIL: the test itself: {unnamed(sample)}")
        return 1
    root = pathlib.Path(repository)
    files = [root / "Main.qml", *sorted((root / "views").rglob("*.qml")), *sorted((root / "modules").rglob("*.qml"))]
    texts = failures = 0
    for file in files:
        text = file.read_text(encoding="utf-8")
        texts += len(re.findall(r"(?<![\w.])Text\s*\{", code(text)))
        for line in unnamed(text):
            print(f"FAIL: {file.relative_to(root)}:{line}: a Text without textFormat (Text.PlainText)")
            failures += 1
    if texts < 100:
        print(f"FAIL: only {texts} Texts found in {len(files)} files")
        return 1
    print(f"{texts} Texts in {len(files)} files, {failures} without a format")
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1]))
