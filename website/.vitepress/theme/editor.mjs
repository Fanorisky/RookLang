// The code editor of the playground. The compiler answers completion and hover.
import { autocompletion, closeBrackets, closeBracketsKeymap, completionKeymap } from '@codemirror/autocomplete'
import { defaultKeymap, history, historyKeymap, indentWithTab, insertNewlineAndIndent, toggleComment } from '@codemirror/commands'
import {
  bracketMatching, codeFolding, foldGutter, foldKeymap, foldService, HighlightStyle, indentOnInput, indentService, indentUnit,
  StreamLanguage, syntaxHighlighting
} from '@codemirror/language'
import { lintGutter, lintKeymap, setDiagnostics } from '@codemirror/lint'
import { highlightSelectionMatches, search, searchKeymap } from '@codemirror/search'
import { Compartment, EditorSelection, EditorState } from '@codemirror/state'
import {
  drawSelection, dropCursor, EditorView, highlightActiveLine, highlightActiveLineGutter, highlightSpecialChars, hoverTooltip,
  keymap, lineNumbers, rectangularSelection
} from '@codemirror/view'
import { tags } from '@lezer/highlight'
import { ask, isCode } from './programs.mjs'

const keywords = new Set(('as extends implements struct enum interface trait fn const let var return if else for in while match break continue true false test ' +
  'import namespace class constructor operator coroutine comptime macro extern private protected public async await yield override static this super').split(' '))

const rook = StreamLanguage.define({
  name: 'rook',
  token(stream) {
    if (stream.eatSpace()) return null
    if (stream.match('//')) { stream.skipToEnd(); return 'comment' }
    if (stream.match(/^"(?:\\.|[^"\\])*"?/)) return 'string'
    if (stream.match(/^(?:0x[\da-fA-F]+|\d+(?:\.\d+)?(?:e[-+]?\d+)?)/)) return 'number'
    const word = stream.match(/^@?[A-Za-z_]\w*/)
    if (!word) { stream.next(); return null }
    if (word[0][0] === '@') return 'meta'
    if (keywords.has(word[0])) return 'keyword'
    if (/^[A-Z]/.test(word[0])) return 'typeName'
    return stream.peek() === '(' ? 'propertyName' : 'variableName'
  },
  languageData: { commentTokens: { line: '//' }, closeBrackets: { brackets: ['(', '[', '{', '"'] }, indentOnInput: /^\s*[}\])]$/ }
})

const colors = HighlightStyle.define([
  { tag: tags.comment, color: '#5a6b62' },
  { tag: tags.string, color: '#a03c14' },
  { tag: tags.number, color: '#8a4b00' },
  { tag: [tags.keyword, tags.meta], color: '#0b6b47' },
  { tag: tags.typeName, color: '#1c55a8' },
  { tag: tags.propertyName, color: '#6a3fa0' }
])

const indentOf = text => /^ */.exec(text)[0].length
const indent = indentService.of((context, at) => {
  const line = context.lineAt(at, 1)
  const before = context.state.doc.lineAt(at)
  let number = before.number - (line.from === before.from ? 1 : 0)
  // Pressing Enter inside a line asks about the text after the cursor.
  let above = context.simulatedBreak != null ? before.text.slice(0, at - before.from) : ''
  if (context.simulatedBreak == null) for (above = ''; number > 0 && !above.trim(); number--) above = context.state.doc.line(number).text
  const open = /[{[(]\s*(?:\/\/.*)?$/.test(above) ? 4 : 0
  const close = /^\s*[}\])]/.test(line.text) ? 4 : 0
  return Math.max(0, indentOf(above) + open - close)
})

const folding = foldService.of((state, from, to) => {
  const line = state.doc.lineAt(from)
  if (!/[{[(]\s*$/.test(line.text)) return null
  const depth = indentOf(line.text)
  for (let n = line.number + 1; n <= state.doc.lines; n++) {
    const next = state.doc.line(n)
    if (next.text.trim() && indentOf(next.text) <= depth) return n > line.number + 1 ? { from: to, to: next.from + indentOf(next.text) } : null
  }
  return null
})

const kinds = { 2: 'method', 3: 'function', 5: 'property', 7: 'class', 8: 'interface', 13: 'enum', 14: 'keyword', 17: 'text', 20: 'enum', 21: 'constant', 22: 'class' }
const place = (state, at) => {
  const line = state.doc.lineAt(at)
  return { line: line.number - 1, character: at - line.from }
}

function completion(file) {
  return async context => {
    const name = file()
    if (!isCode(name)) return null
    const line = context.state.doc.lineAt(context.pos)
    const before = line.text.slice(0, context.pos - line.from)
    const quotes = before.replace(/\\./g, '').replace(/\$\{[^}"]*\}/g, '').split('"').length - 1
    const inside = quotes % 2 === 1
    if (!inside && /\/\//.test(before.replace(/"[^"]*"/g, ''))) return null
    const word = inside ? { from: line.from + before.lastIndexOf('"') + 1 } : context.matchBefore(/\w*$/)
    const dot = !inside && before[word.from - line.from - 1] === '.'
    if (!context.explicit && !inside && !dot && word.from === context.pos) return null
    if (!inside && /\d$/.test(before.slice(0, word.from - line.from + 1)) && !dot) return null
    const known = new Map()
    const items = await ask('language', { method: 'completion', name, text: context.state.doc.toString(), position: place(context.state, context.pos) }).catch(() => null)
    if (context.aborted || !items) return null
    // Other texts than file and key names get the list of all names.
    if (inside && items.some(item => item.kind === 14)) return null
    const behind = items.some(item => item.insertText)
    for (const item of items) {
      if (behind && !item.insertText) continue
      const label = item.insertText || item.label
      if (!known.has(label)) known.set(label, { label, type: kinds[item.kind], detail: item.detail })
    }
    if (!inside && !dot) {
      const current = context.state.sliceDoc(word.from, context.pos)
      for (const [label] of context.state.doc.toString().matchAll(/\b[A-Za-z_]\w*/g)) {
        if (label !== current && !known.has(label)) known.set(label, { label, type: 'variable', boost: -1 })
      }
    }
    return { from: word.from, options: [...known.values()], validFor: inside ? /^[^"]*$/ : /^\w*$/ }
  }
}

function hover(file) {
  return hoverTooltip(async (view, at) => {
    const word = view.state.wordAt(at)
    if (!word || !isCode(file())) return null
    const found = await ask('language', { method: 'hover', name: file(), text: view.state.doc.toString(), position: place(view.state, at) }).catch(() => null)
    if (!found?.contents?.value) return null
    return {
      pos: word.from, end: word.to, above: true,
      create() {
        const dom = document.createElement('div')
        dom.className = 'pg-hover'
        dom.textContent = found.contents.value
        return { dom }
      }
    }
  })
}

// `handlers` are changed(text), moved(line, column), run() and define(name, line, column).
export function createEditor(parent, handlers) {
  const states = new Map()
  let name = ''
  const file = () => name
  const wrapping = new Compartment()
  let wraps = false

  async function format(view) {
    if (!isCode(name)) return true
    const text = view.state.doc.toString()
    const edits = await ask('language', { method: 'formatting', name, text, position: { line: 0, character: 0 } }).catch(() => null)
    if (!edits?.length || view.state.doc.toString() !== text) return true
    const next = edits[0].newText
    // Only the part that differs moves, so the cursor and folds stay.
    let from = 0
    let end = 0
    while (from < text.length && text[from] === next[from]) from++
    while (end < text.length - from && end < next.length - from && text[text.length - 1 - end] === next[next.length - 1 - end]) end++
    view.dispatch({ changes: { from, to: text.length - end, insert: next.slice(from, next.length - end) } })
    return true
  }
  async function define(view) {
    if (!isCode(name)) return true
    const found = await ask('language', { method: 'definition', name, text: view.state.doc.toString(), position: place(view.state, view.state.selection.main.head) }).catch(() => null)
    const target = /^file:\/\/\/work\/(.+)$/.exec(found?.uri || '')
    if (target) handlers.define(target[1], found.range.start.line + 1, found.range.start.character + 1)
    return true
  }

  const extensions = code => [
    wrapping.of(wraps ? EditorView.lineWrapping : []),
    lineNumbers(), highlightActiveLineGutter(), highlightSpecialChars(), history(), foldGutter(), codeFolding(), drawSelection(), dropCursor(),
    EditorState.allowMultipleSelections.of(true), EditorState.tabSize.of(4), indentUnit.of('    '), indent, folding, indentOnInput(), bracketMatching(), closeBrackets(),
    autocompletion({ override: [completion(file)], maxRenderedOptions: 60, icons: false }), rectangularSelection(), highlightActiveLine(),
    highlightSelectionMatches(), search({ top: true }), lintGutter(), hover(file), code ? [rook, syntaxHighlighting(colors)] : [],
    keymap.of([
      { key: 'Mod-Enter', run: () => { handlers.run(); return true } },
      { key: 'Shift-Alt-f', run: view => { format(view); return true } },
      { key: 'F12', run: view => { define(view); return true } },
      { key: 'Enter', run: insertNewlineAndIndent },
      ...closeBracketsKeymap.filter(entry => entry.key !== 'Enter'), ...completionKeymap, ...searchKeymap, ...historyKeymap, ...foldKeymap, ...lintKeymap, indentWithTab, ...defaultKeymap
    ]),
    EditorView.contentAttributes.of({ 'aria-label': 'Code. Press Escape, then Tab, to leave the editor.', autocapitalize: 'off', autocorrect: 'off', spellcheck: 'false' }),
    EditorView.updateListener.of(update => {
      if (update.docChanged && !update.transactions.some(t => t.isUserEvent('load'))) handlers.changed(update.state.doc.toString())
      if (update.selectionSet || update.docChanged) {
        const at = place(update.state, update.state.selection.main.head)
        handlers.moved(at.line + 1, at.character + 1)
      }
    })
  ]
  const fresh = text => EditorState.create({ doc: text, extensions: extensions(isCode(name)) })
  const view = new EditorView({ parent, state: fresh('') })
  parent.view = view

  return {
    // Forgets the undo steps of all files.
    reset() { states.clear(); name = '' },
    forget(file) { states.delete(file) },
    open(next, text) {
      if (name) states.set(name, view.state)
      name = next
      const kept = states.get(next)
      view.setState(kept && kept.doc.toString() === text ? kept : fresh(text))
      this.wrap(wraps)
      const at = place(view.state, view.state.selection.main.head)
      handlers.moved(at.line + 1, at.character + 1)
    },
    wrap(on) {
      wraps = on
      view.dispatch({ effects: wrapping.reconfigure(on ? EditorView.lineWrapping : []) })
    },
    mark(problems) {
      const { doc } = view.state
      const marks = problems.filter(problem => problem.file === name && problem.line <= doc.lines).map(problem => {
        const line = doc.line(problem.line)
        const from = Math.min(line.to, line.from + problem.column - 1)
        const rest = /^\w+/.exec(doc.sliceString(from, line.to))
        const width = problem.width > 1 ? problem.width : rest ? rest[0].length : 1
        return { from, to: Math.min(line.to, from + width), severity: problem.error ? 'error' : 'warning', message: problem.text }
      })
      view.dispatch(setDiagnostics(view.state, marks))
    },
    select(line, column) {
      const target = view.state.doc.line(Math.min(line, view.state.doc.lines))
      const at = Math.min(target.to, target.from + column - 1)
      const word = view.state.wordAt(at)
      view.dispatch({ selection: word ? EditorSelection.range(word.from, word.to) : EditorSelection.cursor(at), effects: EditorView.scrollIntoView(at, { y: 'center' }) })
      view.focus()
    },
    insert(text) {
      view.dispatch(view.state.replaceSelection(text))
      view.focus()
    },
    format: () => format(view),
    comment: () => toggleComment(view),
    focus: () => view.focus(),
    destroy: () => view.destroy()
  }
}
