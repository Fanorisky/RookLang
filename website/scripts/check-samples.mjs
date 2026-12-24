import { readFile, readdir, writeFile } from 'node:fs/promises'
import { spawnSync } from 'node:child_process'
import path from 'node:path'
import { fileURLToPath } from 'node:url'

const dir = path.resolve(path.dirname(fileURLToPath(import.meta.url)), '../samples')
const rook = process.env.ROOK_BIN || 'rook'
const update = process.argv.includes('--update')
const commands = { server: 'check', score: 'test' }
let failed = 0

for (const file of (await readdir(dir)).filter((name) => name.endsWith('.rook')).sort()) {
  const name = path.basename(file, '.rook')
  if (name === 'square') continue
  const result = spawnSync(rook, [commands[name] || 'run', file], { cwd: dir, encoding: 'utf8' })
  if (result.error) throw result.error
  const output = (result.stdout + result.stderr).replaceAll(dir + path.sep, '').trimEnd() + '\n'
  const expected = path.join(dir, name + '.out')
  if (update) await writeFile(expected, output)
  else if (output !== await readFile(expected, 'utf8')) {
    failed += 1
    console.error(`${file} printed:\n${output}`)
  }
}
if (failed) process.exit(1)
