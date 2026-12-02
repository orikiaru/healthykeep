// Some mini-program engines have no AbortController. The component still invalidates
// its pending work on unmount and stops sending the rest of a batch.
export function createScope() {
  if (typeof AbortController === 'function') return new AbortController()
  const signal = { aborted: false }
  return { signal, abort() { signal.aborted = true } }
}
