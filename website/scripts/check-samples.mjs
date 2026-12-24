import { readFile, readdir, writeFile } from 'node:fs/promises'
import { spawn, spawnSync } from 'node:child_process'
import { setTimeout } from 'node:timers/promises'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const dir = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../samples')
const rook = process.env.ROOK_BIN || 'rook'
const update = process.argv.includes('--update')
const commands = { discount: ['test'], words: ['run', '--', 'notes.txt'], release: ['check'] }
let failed = 0

function execute(name) {
  const [command, ...rest] = commands[name] || ['run']
  const result = spawnSync(rook, [command, name + '.rook', ...rest], { cwd: dir, encoding: 'utf8' })
  if (result.error) throw result.error
  return result
}

async function askServer() {
  const server = spawn(rook, ['run', 'notes.rook'], { cwd: dir })
  try {
    const url = 'http://127.0.0.1:8080/notes'
    for (let tries = 0; ; tries += 1) {
      try {
        await (await fetch(url, { method: 'POST', body: 'Buy coffee' })).text()
        break
      } catch (error) {
        if (tries === 50) throw error
        await setTimeout(100)
      }
    }
    return await (await fetch(url, { method: 'POST', body: 'Call Rani' })).text()
  } finally {
    server.kill()
  }
}

for (const file of (await readdir(dir)).filter((name) => name.endsWith('.rook')).sort()) {
  const name = path.basename(file, '.rook')
  let output
  if (name === 'notes') output = await askServer()
  else {
    const result = execute(name)
    output = result.stdout + result.stderr
    if (name === 'release') {
      if (result.status) {
        failed += 1
        console.error(output)
      }
      continue
    }
  }
  output = output.replaceAll(dir + path.sep, '').trimEnd() + '\n'
  const expected = path.join(dir, name + '.out')
  if (update) await writeFile(expected, output)
  else if (output !== await readFile(expected, 'utf8')) {
    failed += 1
    console.error(`${file} printed:\n${output}`)
  }
}
if (failed) process.exit(1)
