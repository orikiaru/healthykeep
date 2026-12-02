import { basicRequestTimeout } from "../../client/src/services/origin.mjs";

export async function readRecord(api, path, signal, options = {}) {
  const request = new AbortController();
  const cancel = () => request.abort();
  signal?.throwIfAborted();
  signal?.addEventListener("abort", cancel, {once:true});
  const timer = setTimeout(cancel, basicRequestTimeout);
  try {
    return await api(path, {...options, signal:request.signal});
  } catch (error) {
    if (!signal?.aborted && request.signal.aborted) throw Error("档案服务连接超时，请检查网络后重试。");
    if (error instanceof TypeError) throw Error("网络连接失败，请重试。");
    throw error;
  } finally {
    clearTimeout(timer);
    signal?.removeEventListener("abort", cancel);
  }
}
