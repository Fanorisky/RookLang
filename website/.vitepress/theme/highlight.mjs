const KEYWORDS = new Set(['import', 'as', 'namespace', 'class', 'extends', 'implements', 'struct', 'enum', 'interface', 'trait', 'fn', 'constructor', 'operator', 'coroutine', 'comptime', 'extern', 'private', 'async', 'await', 'yield', 'override', 'static', 'const', 'let', 'var', 'return', 'if', 'else', 'for', 'in', 'while', 'match', 'break', 'continue', 'this', 'super', 'true', 'false', 'test'])
const TYPES = new Set(['Int', 'Float', 'Float32', 'Bool', 'String', 'Bytes', 'Task', 'Void', 'Option'])
const FUNCS = new Set(['print', 'str'])

function escapeHtml(text) {
  return text.replace(/&/g, '&amp;').replace(/</g, '&lt;').replace(/>/g, '&gt;')
}

export function highlightRook(source) {
  let out = ''
  let i = 0
  while (i < source.length) {
    const rest = source.slice(i)
    if (rest.startsWith('//')) {
      const end = rest.indexOf('\n')
      const chunk = end === -1 ? rest : rest.slice(0, end)
      out += `<span class="c">${escapeHtml(chunk)}</span>`
      i += chunk.length
      continue
    }
    if (rest[0] === '"') {
      let j = 1
      while (j < rest.length && rest[j] !== '"') j += rest[j] === '\\' ? 2 : 1
      const chunk = rest.slice(0, Math.min(rest.length, j + 1))
      out += `<span class="s">${escapeHtml(chunk)}</span>`
      i += chunk.length
      continue
    }
    const word = rest.match(/^[A-Za-z_][A-Za-z0-9_]*/)
    if (word) {
      const token = word[0]
      const cls = KEYWORDS.has(token) ? 'k' : TYPES.has(token) || /^[A-Z]/.test(token) ? 't' : FUNCS.has(token) ? 'f' : ''
      out += cls ? `<span class="${cls}">${escapeHtml(token)}</span>` : escapeHtml(token)
      i += token.length
      continue
    }
    const num = rest.match(/^(?:0x[0-9a-fA-F]+|[0-9]+(?:\.[0-9]+)?)/)
    if (num) {
      out += `<span class="n">${num[0]}</span>`
      i += num[0].length
      continue
    }
    out += escapeHtml(rest[0])
    i += 1
  }
  return out
}
