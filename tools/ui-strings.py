"""Lists the button, label, list-item and tooltip texts in src/ that a language file doesn't translate yet.

    python tools/ui-strings.py resources/languages/es.txt

Menu texts are listed by the app itself: Tonematic --write-translation-template <file>.
Texts joined to others at runtime (ending in a space) and bare abbreviations are left out.
"""
import glob, os, re, sys

QUOTED = r'"((?:[^"\\]|\\.)+)"'
PATTERNS = [r'TextButton\s*\w*\s*[\{\(]\s*' + QUOTED, r'ToggleButton\s*\w*\s*[\{\(]\s*' + QUOTED,
            r'setButtonText\s*\(\s*' + QUOTED, r'\.setText\s*\(\s*' + QUOTED + r'\s*,\s*juce::dontSend',
            r'addItem\s*\(\s*' + QUOTED + r'\s*,\s*\d', r'addButton\s*\(\s*' + QUOTED,
            r'Label\s+\w+\s*\{\s*\{\s*\}\s*,\s*' + QUOTED, r'addSectionHeading\s*\(\s*' + QUOTED,
            r'setTextWhenNothingSelected\s*\(\s*' + QUOTED, r'setTooltip\s*\(\s*' + QUOTED]


def texts(source):
    found = set()

    for path in glob.glob(os.path.join(source, '**', '*.*'), recursive=True):
        if not path.endswith(('.h', '.cpp')) or 'sandbox' in path:
            continue

        code = open(path, encoding='utf-8', errors='replace').read()

        for pattern in PATTERNS:
            found.update(m.group(1) for m in re.finditer(pattern, code))

        for line in code.splitlines():
            if 'TextButton' in line or 'ToggleButton' in line:
                found.update(re.findall(r'\w+\s*\{\s*' + QUOTED + r'\s*\}', line))

        for m in re.finditer(r'addItemList\s*\(\s*\{([^}]*)\}', code):
            found.update(re.findall(QUOTED, m.group(1)))

    return {t for t in found if re.search('[A-Za-z]{2}', t) and '\\' not in t and not t.endswith(' ')
            and not re.fullmatch(r'[A-Z0-9 /.+-]{1,6}', t)}


def translated(language_file):
    return set(re.findall(r'^' + QUOTED + r'\s*=', open(language_file, encoding='utf-8').read(), re.M))


if __name__ == '__main__':
    root = os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'src')
    done = translated(sys.argv[1]) if len(sys.argv) > 1 else set()

    for text in sorted(texts(root) - done):
        print(text)
