export default {
  name: 'rook',
  scopeName: 'source.rook',
  patterns: [
    { name: 'comment.line.double-slash.rook', match: '//.*$' },
    { name: 'comment.block.rook', begin: '/\\*', end: '\\*/' },
    { name: 'string.quoted.double.rook', begin: '"', end: '"', patterns: [
      { name: 'constant.character.escape.rook', match: '\\\\.' },
      { name: 'variable.interpolation.rook', match: '\\$\\{[^}]*\\}' }
    ] },
    { name: 'constant.numeric.rook', match: '\\b(?:0x[0-9a-fA-F]+|[0-9]+(?:\\.[0-9]+)?)\\b' },
    { name: 'constant.language.rook', match: '\\b(?:true|false)\\b' },
    { name: 'keyword.control.rook', match: '\\b(?:import|as|namespace|class|extends|struct|enum|interface|trait|fn|constructor|async|await|yield|override|static|let|var|return|if|else|for|in|while|match|break|continue|new|test)\\b' },
    { name: 'support.type.rook', match: '\\b(?:Int|Float|Float32|Bool|String|Bytes|Task|Void|Option)\\b' },
    { name: 'entity.name.type.rook', match: '\\b[A-Z][A-Za-z0-9_]*\\b' },
    { name: 'support.function.rook', match: '\\b(?:print|str)\\b' }
  ]
}
