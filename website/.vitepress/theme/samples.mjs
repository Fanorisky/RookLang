const sources = import.meta.glob('../../samples/*.rook', { query: '?raw', import: 'default', eager: true })
const outputs = import.meta.glob('../../samples/*.out', { query: '?raw', import: 'default', eager: true })

export function sample(name, command = 'run') {
  return {
    file: name + '.rook',
    command: `rook ${command} ${name}.rook`,
    source: sources[`../../samples/${name}.rook`].trimEnd(),
    output: (outputs[`../../samples/${name}.out`] || '').trimEnd()
  }
}
