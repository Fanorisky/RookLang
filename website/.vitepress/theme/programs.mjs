import { withBase } from 'vitepress'

let worker
let serial = 0
const waiting = new Map()

// Asks the compiler that serves the editor. Programs run in another worker, which Stop ends.
export function ask(job, data = {}) {
  if (!worker) {
    worker = new Worker(withBase('/playground/worker.js'))
    worker.onmessage = ({ data }) => {
      const { done, fail } = waiting.get(data.id)
      waiting.delete(data.id)
      if (data.error) fail(new Error(data.error))
      else done(data.result)
    }
    worker.onerror = () => {
      for (const { fail } of waiting.values()) fail(new Error('The compiler could not start in this browser.'))
      waiting.clear()
      worker = undefined
    }
  }
  return new Promise((done, fail) => {
    waiting.set(++serial, { done, fail })
    worker.postMessage({ id: serial, job, ...data })
  })
}

export const isCode = name => name.endsWith('.rk') || name.endsWith('.rook')
export const validName = name => /^[\w-]+(\/[\w-]+)*\.(rk|rook|txt|json|csv)$/.test(name)

const toText = bytes => {
  let text = ''
  for (const byte of bytes) text += String.fromCharCode(byte)
  return btoa(text).replaceAll('+', '-').replaceAll('/', '_').replace(/=+$/, '')
}
const toBytes = text => Uint8Array.from(atob(text.replaceAll('-', '+').replaceAll('_', '/')), c => c.charCodeAt(0))
const pipe = async (bytes, stream) => new Uint8Array(await new Response(new Blob([bytes]).stream().pipeThrough(stream)).arrayBuffer())

// The part of a link after #. A single file keeps the form that links always had.
export async function encode(files, argument) {
  if (Object.keys(files).length === 1) return 'code=' + toText(new TextEncoder().encode(files['main.rk']))
  const bytes = new TextEncoder().encode(JSON.stringify({ files, argument }))
  return 'files=' + toText(await pipe(bytes, new CompressionStream('deflate-raw')))
}
// Older projects and shared links use .rook. Keep both files if the new name is taken.
function upgrade(files) {
  if (!files) return
  for (const name of Object.keys(files)) {
    const next = name.replace(/\.rook$/, '.rk')
    if (Object.hasOwn(files, next)) continue
    files[next] = files[name]
    delete files[name]
  }
}

export async function decode(hash) {
  if (hash.startsWith('code=')) return { files: { 'main.rk': new TextDecoder('utf-8', { fatal: true }).decode(toBytes(hash.slice(5))) }, argument: '' }
  const { files, argument } = JSON.parse(new TextDecoder().decode(await pipe(toBytes(hash.slice(6)), new DecompressionStream('deflate-raw'))))
  upgrade(files)
  if (typeof files?.['main.rk'] !== 'string' || Object.entries(files).some(([name, text]) => !validName(name) || typeof text !== 'string')) {
    throw new Error('Not a program')
  }
  return { files, argument: typeof argument === 'string' ? argument : '' }
}

// Programs that the visitor wrote, newest first. They stay in this browser.
const storage = 'rook-playground-programs'
export function loadPrograms() {
  try {
    const saved = JSON.parse(localStorage.getItem(storage))
    if (Array.isArray(saved?.programs)) {
      for (const program of saved.programs) upgrade(program.files)
      return saved
    }
  } catch {}
  return { programs: [], last: '' }
}
export function savePrograms(state) {
  try {
    localStorage.setItem(storage, JSON.stringify(state))
    return true
  } catch { return false }
}
