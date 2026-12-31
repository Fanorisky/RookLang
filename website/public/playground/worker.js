// Runs programs, or answers the editor of the playground, away from the page.
importScripts('rook.js')

let compiled
const load = () => (compiled ??= fetch('rook.wasm').then(async (response) => {
  if (!response.ok) throw new Error('The compiler could not be downloaded.')
  return WebAssembly.compile(await response.arrayBuffer())
}))

async function create(print, printErr) {
  const binary = await load()
  return createRook({
    instantiateWasm(imports, done) {
      WebAssembly.instantiate(binary, imports).then((instance) => done(instance, binary))
      return {}
    },
    print,
    printErr
  })
}

function write(FS, files) {
  for (const [name, text] of Object.entries(files)) {
    const path = '/work/' + name
    FS.mkdirTree(path.slice(0, path.lastIndexOf('/')))
    FS.writeFile(path, text)
  }
}

async function execute({ id, name, mode, argument = '', files = {}, source }) {
  let lines = []
  let last = 0
  const flush = () => {
    if (lines.length) postMessage({ id, lines })
    lines = []
    last = Date.now()
  }
  const add = (text, error) => {
    lines.push({ text: text.replaceAll('/work/', ''), error })
    if (Date.now() - last > 40) flush()
  }
  try {
    const rook = await create((text) => add(text, false), (text) => add(text, true))
    rook.FS.mkdir('/work')
    rook.FS.chdir('/work')
    write(rook.FS, { ...files, [name]: source })
    postMessage({ id, started: true })
    const path = '/work/' + name
    const start = performance.now()
    let status = 0
    if (mode === 'c') {
      const code = rook.emitC(path)
      if (code) add(code, false)
      else status = 1
    } else status = mode === 'test' ? rook.test(path) : rook.run(path, argument)
    flush()
    postMessage({ id, status, time: performance.now() - start })
  } catch (error) {
    add(String(error?.message || error), true)
    flush()
    postMessage({ id, status: 1, time: 0 })
  }
}

let service
let serial = 0
const opened = new Map()
const uri = (name) => 'file:///work/' + name

function ask(rook, method, params) {
  return JSON.parse(rook.language(JSON.stringify({ jsonrpc: '2.0', id: ++serial, method: 'textDocument/' + method, params })))
}
function open(rook, name, text) {
  const method = opened.has(name) ? 'didChange' : 'didOpen'
  opened.set(name, text)
  return ask(rook, method, { textDocument: { uri: uri(name), version: ++serial, languageId: 'rook', text }, contentChanges: [{ text }] })
}

const jobs = {
  // The mistakes and warnings of every file.
  check(rook, { files }) {
    const problems = []
    const add = (problem) => {
      if (!problems.some((p) => p.text === problem.text && p.file === problem.file && p.line === problem.line)) problems.push(problem)
    }
    for (const name of [...opened.keys()]) {
      if (name in files) continue
      ask(rook, 'didClose', { textDocument: { uri: uri(name) } })
      opened.delete(name)
      rook.FS.unlink('/work/' + name)
    }
    write(rook.FS, files)
    const names = Object.keys(files)
    // A file may import another one, so with several of them all are up to date before the check counts.
    if (names.length > 1) for (const name of names) open(rook, name, files[name])
    for (const name of names) {
      for (const { params } of open(rook, name, files[name])) {
        for (const { range, severity, message } of params?.diagnostics || []) {
          const at = /^(?:\/work\/)?([\w/-]+\.(?:rk|rook)):(\d+):(\d+): (?:error: )?([^]*)$/.exec(message)
          if (at) add({ file: at[1], line: +at[2], column: +at[3], error: true, text: at[4] })
          else add({ file: name, line: range.start.line + 1, column: range.start.character + 1, width: range.end.character - range.start.character, error: severity === 1, text: message })
        }
      }
    }
    return problems
  },
  language(rook, { method, name, text, position }) {
    if (opened.get(name) !== text) open(rook, name, text)
    return ask(rook, method, { textDocument: { uri: uri(name) }, position, options: {} })[0]?.result ?? null
  }
}

async function answer(data) {
  try {
    service ??= create(console.log, console.warn).then((rook) => {
      rook.FS.mkdir('/work')
      return rook
    })
    postMessage({ id: data.id, result: jobs[data.job](await service, data) })
  } catch (error) {
    service = undefined
    opened.clear()
    postMessage({ id: data.id, error: 'The compiler stopped: ' + (error?.message || error) })
  }
}

onmessage = ({ data }) => data.job ? answer(data) : execute(data)
