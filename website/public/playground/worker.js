importScripts('rook.js')

let compiled
const load = () => (compiled ??= fetch('rook.wasm').then(async (response) => {
  if (!response.ok) throw new Error('The compiler could not be downloaded.')
  return WebAssembly.compile(await response.arrayBuffer())
}))

onmessage = async ({ data }) => {
  const { id, name, source, mode, argument = '', files = {} } = data
  let lines = []
  let last = 0
  const flush = () => {
    if (lines.length) postMessage({ id, lines })
    lines = []
    last = Date.now()
  }
  const write = (text, error) => {
    lines.push({ text: text.replaceAll('/work/', ''), error })
    if (Date.now() - last > 40) flush()
  }
  try {
    const binary = await load()
    const rook = await createRook({
      instantiateWasm(imports, done) {
        WebAssembly.instantiate(binary, imports).then((instance) => done(instance, binary))
        return {}
      },
      print: (text) => write(text, false),
      printErr: (text) => write(text, true)
    })
    rook.FS.mkdir('/work')
    rook.FS.chdir('/work')
    for (const [file, text] of Object.entries(files)) rook.FS.writeFile(file, text)
    rook.FS.writeFile(name, source)
    postMessage({ id, started: true })
    const path = '/work/' + name
    const start = performance.now()
    let status = 0
    if (mode === 'c') {
      const code = rook.emitC(path)
      if (code) write(code, false)
      else status = 1
    } else status = mode === 'test' ? rook.test(path) : rook.run(path, argument)
    flush()
    postMessage({ id, status, time: performance.now() - start })
  } catch (error) {
    write(String(error?.message || error), true)
    flush()
    postMessage({ id, status: 1, time: 0 })
  }
}
