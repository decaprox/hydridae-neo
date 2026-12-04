// A small language server of our own (LSP over stdin/stdout: completion and hover) on `jedi`, the
// engine of pylsp: started by the editor on its machine, or by the engine on its own for a client
// (X-34), when no other server is there. `python3 -c` runs it; it exits with 3 without jedi.
#pragma once

namespace hy::protocol {

inline constexpr const char *jedi_server = R"py(
import sys, json
try:
    import jedi
except ImportError:
    sys.exit(3)
docs = {}
KINDS = {'module': 9, 'class': 7, 'instance': 6, 'function': 3, 'param': 6, 'path': 17,
         'keyword': 14, 'property': 10, 'statement': 6}
def read():
    length = None
    while True:
        line = sys.stdin.buffer.readline()
        if not line:
            return None
        line = line.strip()
        if not line:
            break
        key, _, value = line.partition(b':')
        if key.strip().lower() == b'content-length':
            length = int(value)
    return json.loads(sys.stdin.buffer.read(length))
def write(message):
    body = json.dumps(message).encode()
    sys.stdout.buffer.write(b'Content-Length: %d\r\n\r\n' % len(body) + body)
    sys.stdout.buffer.flush()
while True:
    m = read()
    if m is None:
        break
    method, mid = m.get('method'), m.get('id')
    if method == 'initialize':
        write({'jsonrpc': '2.0', 'id': mid, 'result': {'capabilities': {
            'textDocumentSync': 1, 'completionProvider': {'triggerCharacters': ['.']},
            'hoverProvider': True}}})
    elif method == 'textDocument/didOpen':
        d = m['params']['textDocument']
        docs[d['uri']] = d['text']
    elif method == 'textDocument/didChange':
        docs[m['params']['textDocument']['uri']] = m['params']['contentChanges'][-1]['text']
    elif method == 'textDocument/completion':
        p = m['params']
        text, pos = docs.get(p['textDocument']['uri'], ''), p['position']
        items = []
        try:
            for c in jedi.Script(text).complete(pos['line'] + 1, pos['character']):
                items.append({'label': c.name, 'kind': KINDS.get(c.type, 1),
                              'detail': c.description, 'insertText': c.name})
        except Exception:
            pass
        write({'jsonrpc': '2.0', 'id': mid, 'result': items})
    elif method == 'textDocument/hover':
        p = m['params']
        text, pos = docs.get(p['textDocument']['uri'], ''), p['position']
        value = ''
        try:
            for d in jedi.Script(text).help(pos['line'] + 1, pos['character']):
                if d.type == 'keyword':
                    continue  # the editor explains Python in Hydridae instead
                value = d.docstring()
                if value:
                    break
        except Exception:
            pass
        write({'jsonrpc': '2.0', 'id': mid, 'result':
               {'contents': {'kind': 'plaintext', 'value': value}} if value else None})
    elif method == 'shutdown':
        write({'jsonrpc': '2.0', 'id': mid, 'result': None})
    elif method == 'exit':
        break
    elif mid is not None:
        write({'jsonrpc': '2.0', 'id': mid, 'result': None})
)py";

} // namespace hy::protocol
