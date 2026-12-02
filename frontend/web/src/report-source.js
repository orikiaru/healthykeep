export const sourceFileTypes = "image/jpeg,image/png,image/webp,application/pdf";
const maxSourceBytes = 8 * 1024 * 1024;

export function checkedSourceFile(file) {
  if (!file?.size) throw Error("请选择有内容的照片或 PDF。");
  if (file.size > maxSourceBytes) throw Error("来源原件超过 8 MiB，请缩小后选择。");
  const extensions = { jpg: "image/jpeg", jpeg: "image/jpeg", png: "image/png", webp: "image/webp", pdf: "application/pdf" };
  const mime = file.type || extensions[file.name.split(".").pop().toLowerCase()];
  if (!sourceFileTypes.split(",").includes(mime)) throw Error("请选择 JPEG、PNG、WebP 照片或 PDF。");
  return file.type ? file : new File([file], file.name, { type: mime, lastModified: file.lastModified });
}

export async function openSourcePdf(file, signal, readerPath = "./reader/") {
  const reader = new URL(readerPath, document.baseURI);
  const pdfjs = await import(/* @vite-ignore */ new URL("pdf.mjs", reader).href);
  pdfjs.GlobalWorkerOptions.workerSrc = new URL("pdf.worker.mjs", reader).href;
  const data = await file.arrayBuffer();
  signal.throwIfAborted();
  const task = pdfjs.getDocument({ data, isEvalSupported: false, cMapPacked: true,
    cMapUrl: new URL("cmaps/", reader).href, standardFontDataUrl: new URL("fonts/", reader).href });
  const destroy = () => { void task.destroy().catch(() => {}); };
  signal.addEventListener("abort", destroy, { once: true });
  const close = () => {
    signal.removeEventListener("abort", destroy);
    if (!signal.aborted) destroy();
  };
  try {
    const pdf = await task.promise;
    signal.throwIfAborted();
    return { pdf, close };
  } catch (error) {
    close();
    throw error;
  }
}

export async function drawSourcePage(pdf, number, maxEdge, signal) {
  const page = await pdf.getPage(number);
  const canvas = document.createElement("canvas");
  try {
    signal.throwIfAborted();
    const size = page.getViewport({ scale: 1 });
    const viewport = page.getViewport({ scale: maxEdge / Math.max(size.width, size.height) });
    canvas.width = Math.max(1, Math.ceil(viewport.width));
    canvas.height = Math.max(1, Math.ceil(viewport.height));
    const render = page.render({ viewport, canvasContext: canvas.getContext("2d", { alpha: false }) });
    const cancel = () => render.cancel();
    signal.addEventListener("abort", cancel, { once: true });
    try {
      await render.promise;
      return canvas;
    } finally {
      signal.removeEventListener("abort", cancel);
    }
  } finally {
    page.cleanup();
  }
}

export async function makeThumbnail(file, signal, readerPath) {
  let canvas;
  if (file.type === "application/pdf") {
    const doc = await openSourcePdf(file, signal, readerPath);
    try {
      canvas = await drawSourcePage(doc.pdf, 1, 320, signal);
    } finally {
      doc.close();
    }
  } else {
    const image = new Image();
    const url = URL.createObjectURL(file);
    try {
      image.src = url;
      await image.decode();
      signal.throwIfAborted();
      const scale = Math.min(1, 320 / Math.max(image.naturalWidth, image.naturalHeight));
      canvas = document.createElement("canvas");
      canvas.width = Math.max(1, Math.round(image.naturalWidth * scale));
      canvas.height = Math.max(1, Math.round(image.naturalHeight * scale));
      const ctx = canvas.getContext("2d", { alpha: false });
      ctx.fillStyle = "#fff";
      ctx.fillRect(0, 0, canvas.width, canvas.height);
      ctx.drawImage(image, 0, 0, canvas.width, canvas.height);
    } finally {
      URL.revokeObjectURL(url);
    }
  }
  try {
    const jpeg = await new Promise(resolve => canvas.toBlob(resolve, "image/jpeg", 0.78));
    if (!jpeg || jpeg.type !== "image/jpeg" || jpeg.size > 100 * 1024) throw Error("无法生成来源缩略图。");
    return jpeg;
  } finally {
    canvas.width = canvas.height = 1;
  }
}

export async function storePdfSource(api, file, signal) {
  const saved = await api("/api/report/source?name=" + encodeURIComponent(file.name), {
    method: "POST", headers: {"Content-Type": file.type}, body: file, signal,
  });
  signal.throwIfAborted();
  const id = Number(saved.sourceId);
  if (!Number.isSafeInteger(id) || id <= 0) throw Error("来源保存失败，请重试。");
  const source = {id, name: file.name, mimeType: file.type, hasThumbnail: Boolean(saved.hasThumbnail)};
  if (!source.hasThumbnail) {
    try {
      const image = await makeThumbnail(file, signal);
      signal.throwIfAborted();
      await api("/api/report/source/thumbnail?id=" + id, {
        method: "PUT", headers: {"Content-Type": "image/jpeg"}, body: image, signal,
      });
      source.hasThumbnail = true;
    } catch (error) {
      signal.throwIfAborted();
      if (error.status === 401 || error.status === 403) throw error;
      // The original is usable even when a first-page preview cannot be created.
    }
  }
  return source;
}

// A report editor shares one thumbnail per source across all of its metric rows.
export function createSourcePreviews(api) {
  const controller = new AbortController();
  const cache = new Map();
  const urls = new Set();
  function thumbnail(source) {
    if (!cache.has(source.id)) {
      const signal = controller.signal;
      const load = async () => {
        let blob;
        if (source.file) blob = await makeThumbnail(source.file, signal);
        else if (source.hasThumbnail) blob = await api("/api/report/source/thumbnail?id=" + source.id, { signal }, "blob");
        else if (source.id > 0 && source.mimeType === "application/pdf") {
          const firstPage = await api("/api/report/source?id=" + source.id + "&page=1", { signal }, "blob");
          blob = await makeThumbnail(firstPage, signal);
        }
        else return null;
        signal.throwIfAborted();
        const url = URL.createObjectURL(blob);
        urls.add(url);
        return { blob, url };
      };
      cache.set(source.id, load().catch(error => { cache.delete(source.id); throw error; }));
    }
    return cache.get(source.id);
  }
  function close() {
    controller.abort();
    for (const url of urls) URL.revokeObjectURL(url);
    urls.clear();
    cache.clear();
  }
  return { thumbnail, close };
}
