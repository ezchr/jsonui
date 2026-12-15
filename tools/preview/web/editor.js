const tokenPattern = /\/\/[^\r\n]*|\/\*[\s\S]*?(?:\*\/|$)|"(?:\\[\s\S]|[^"\\])*(?:"|$)|-?(?:0|[1-9]\d*)(?:\.\d+)?(?:[eE][+-]?\d+)?|\b(?:true|false|null)\b|[{}\[\],:]/g;

export function tokenize(source) {
    const keySuffix = /\s*:/y;
    const tokens = [];
    let end = 0;
    for (const match of source.matchAll(tokenPattern)) {
        const text = match[0];
        const start = match.index;
        if (start > end)
            tokens.push({ text: source.slice(end, start), kind: '' });
        end = start + text.length;
        let kind;
        if (text.startsWith('//') || text.startsWith('/*'))
            kind = 'comment';
        else if (text.startsWith('"')) {
            keySuffix.lastIndex = end;
            kind = keySuffix.test(source) ? 'key' : /[#$@]/.test(text) ? 'reference' : 'string';
        }
        else if (/^-?\d/.test(text))
            kind = 'number';
        else if (/^(true|false|null)$/.test(text))
            kind = 'literal';
        else
            kind = 'punctuation';
        tokens.push({ text, kind });
    }
    if (end < source.length)
        tokens.push({ text: source.slice(end), kind: '' });
    return tokens;
}

export function createEditor({ textarea, highlight, lines, cursor, onChange, native = false }) {
    if (native) {
        textarea.closest('.code-editor').classList.add('native-editor');
        highlight.hidden = true;
        lines.hidden = true;
    }
    function syncScroll() {
        highlight.scrollTop = textarea.scrollTop;
        highlight.scrollLeft = textarea.scrollLeft;
        lines.scrollTop = textarea.scrollTop;
    }

    function updateCursor() {
        const before = textarea.value.slice(0, textarea.selectionStart);
        const row = before.split('\n').length;
        const column = before.length - before.lastIndexOf('\n');
        cursor.textContent = `Ln ${row}, Col ${column}`;
    }

    function updateHighlight() {
        if (native) { updateCursor(); return; }
        const fragment = document.createDocumentFragment();
        for (const token of tokenize(textarea.value)) {
            if (!token.kind) {
                fragment.append(document.createTextNode(token.text));
                continue;
            }
            const span = document.createElement('span');
            span.className = `token-${token.kind}`;
            span.textContent = token.text;
            fragment.append(span);
        }
        fragment.append(document.createTextNode('\n'));
        highlight.replaceChildren(fragment);
        const count = textarea.value.split('\n').length;
        lines.textContent = Array.from({ length: count }, (_, i) => i + 1).join('\n') + '\n';
        syncScroll();
        updateCursor();
    }

    function changed() {
        updateHighlight();
        onChange(textarea.value);
    }

    textarea.addEventListener('input', changed);
    textarea.addEventListener('scroll', syncScroll);
    for (const event of ['click', 'keyup', 'select'])
        textarea.addEventListener(event, updateCursor);
    textarea.addEventListener('keydown', event => {
        if (native || event.ctrlKey || event.metaKey || event.altKey || event.isComposing)
            return;
        if (event.key === 'Tab') {
            event.preventDefault();
            const start = textarea.selectionStart;
            const end = textarea.selectionEnd;
            if (event.shiftKey) {
                const line = textarea.value.lastIndexOf('\n', start - 1) + 1;
                const spaces = /^ {1,4}/.exec(textarea.value.slice(line))?.[0].length || 0;
                if (spaces) {
                    textarea.setRangeText('', line, line + spaces, 'preserve');
                    changed();
                }
            } else {
                textarea.setRangeText('    ', start, end, 'end');
                changed();
            }
        } else if (event.key === 'Enter' && !event.isComposing) {
            event.preventDefault();
            const start = textarea.selectionStart;
            const end = textarea.selectionEnd;
            const before = textarea.value.slice(textarea.value.lastIndexOf('\n', start - 1) + 1, start);
            const indent = /^\s*/.exec(before)[0];
            const open = /[{\[]\s*$/.test(before);
            const close = /^\s*[}\]]/.test(textarea.value.slice(end));
            const insertion = '\n' + indent + (open ? '    ' : '');
            textarea.setRangeText(insertion + (open && close ? '\n' + indent : ''), start, end, 'end');
            textarea.selectionStart = textarea.selectionEnd = start + insertion.length;
            changed();
        }
    });

    return {
        get value() { return textarea.value; },
        set value(text) {
            textarea.value = text;
            textarea.scrollTop = 0;
            textarea.scrollLeft = 0;
            textarea.setSelectionRange(0, 0);
            updateHighlight();
        },
        insert(text) {
            textarea.setRangeText(text, textarea.selectionStart, textarea.selectionEnd, 'end');
            changed();
            textarea.focus({ preventScroll: true });
        },
        focus() { textarea.focus({ preventScroll: true }); }
    };
}
