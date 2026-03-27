const sources = import.meta.glob(['../../samples/*.rook', '../../samples/ledger/src/main.rook'], { query: '?raw', import: 'default', eager: true })
const outputs = import.meta.glob('../../samples/*.out', { query: '?raw', import: 'default', eager: true })

export function sample(name, command = 'run') {
  return {
    name,
    file: name + '.rook',
    command: `rook ${command} ${name}.rook`,
    source: sources[`../../samples/${name}.rook`].trimEnd(),
    output: (outputs[`../../samples/${name}.out`] || '').trimEnd()
  }
}

export const ledger = {
  name: 'ledger',
  file: 'src/main.rook',
  command: 'rook run --trust-plugins',
  source: sources['../../samples/ledger/src/main.rook'].trimEnd(),
  output: outputs['../../samples/ledger.out'].trimEnd()
}

const notes = 'to be or not to be\nthat is the question\nwhether it is nobler\n'

export const examples = [
  { title: 'Unpaid invoices', ...sample('invoices') },
  { title: 'Mandelbrot set', ...sample('mandelbrot') },
  { title: 'Tests', ...sample('discount', 'test'), mode: 'test' },
  { title: 'Read a JSON config', ...sample('config') },
  { title: 'Count words in a file', ...sample('words'), argument: 'notes.txt', files: { 'notes.txt': notes } },
  { title: 'Async tasks', ...sample('async') },
  { title: 'Bindings', ...sample('bindings') },
  { title: 'Enums', ...sample('shapes') },
  { title: 'Structs', ...sample('structs') },
  { title: 'Closures', ...sample('closures') },
  { title: 'Generics', ...sample('generics') },
  { title: 'Coroutines', ...sample('coroutines') },
  { title: 'Classes', ...sample('classes') },
  { title: 'Compile-time work', ...sample('comptime') },
  { title: 'A missing case', ...sample('overdue') }
]
