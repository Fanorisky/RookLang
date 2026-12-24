import { withBase } from 'vitepress'

let worker
let job
let serial = 0

function stopWorker() {
  worker?.terminate()
  worker = undefined
}

function finish(result) {
  const current = job
  job = undefined
  current?.end(result)
}

export function stop(message = 'Stopped') {
  if (!job) return
  stopWorker()
  finish({ status: 1, message })
}

export function run(request, { started, lines }) {
  stop('Stopped by another run')
  if (!worker) {
    worker = new Worker(withBase('/playground/worker.js'))
    worker.onerror = () => {
      stopWorker()
      finish({ status: 1, message: 'The compiler could not start in this browser.' })
    }
    worker.onmessage = ({ data }) => {
      if (data.id !== job?.id) return
      if (data.started) job.started()
      else if (data.lines) {
        job.size += data.lines.reduce((sum, line) => sum + line.text.length + 1, 0)
        job.lines(data.lines)
        if (job.size > 400000) stop('Stopped after 400,000 characters of output')
      } else finish(data)
    }
  }
  return new Promise((end) => {
    job = { id: ++serial, size: 0, started, lines, end }
    worker.postMessage({ id: serial, ...request })
  })
}
