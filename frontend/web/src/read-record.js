export async function readRecord(api, path, signal) {
  const request = new AbortController();
  const cancel = () => request.abort();
  signal.throwIfAborted();
  signal.addEventListener("abort", cancel, {once:true});
  const timer = setTimeout(cancel, 12000);
  try {
    return await api(path, {signal:request.signal});
  } catch (error) {
    if (!signal.aborted && request.signal.aborted) throw Error("读取超时，请重试。");
    if (error instanceof TypeError) throw Error("网络连接失败，请重试。");
    throw error;
  } finally {
    clearTimeout(timer);
    signal.removeEventListener("abort", cancel);
  }
}
