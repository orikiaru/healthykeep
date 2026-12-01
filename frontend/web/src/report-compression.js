const targetBytes = 100 * 1024;
const maxPixels = 32_000_000;

function outputFile(blob, original, name = original.name) {
  return new File([blob], name, { type: blob.type, lastModified: original.lastModified });
}

async function compressImage(source, budget, signal) {
  const longest = Math.max(source.width, source.height);
  if (!longest || source.width * source.height > maxPixels) return null;
  const canvas = document.createElement("canvas");
  const context = canvas.getContext("2d", { alpha: false });
  let best;
  try {
    // Keep printed labels legible when many pages share the document budget.
    for (const edge of [2400, 1800, 1440]) {
      signal?.throwIfAborted();
      const scale = Math.min(1, edge / longest);
      const width = Math.max(1, Math.round(source.width * scale));
      const height = Math.max(1, Math.round(source.height * scale));
      if (best && canvas.width === width && canvas.height === height) continue;
      canvas.width = width;
      canvas.height = height;
      context.fillStyle = "#fff";
      context.fillRect(0, 0, width, height);
      context.drawImage(source, 0, 0, width, height);
      for (const quality of [0.86, 0.7, 0.55]) {
        signal?.throwIfAborted();
        const blob = await new Promise(resolve => canvas.toBlob(resolve, "image/jpeg", quality));
        if (!blob || blob.type !== "image/jpeg") return null;
        if (!best || blob.size < best.blob.size) best = { blob, width, height };
        if (blob.size <= budget) return { blob, width, height };
      }
    }
    return best;
  } finally {
    canvas.width = canvas.height = 1;
  }
}

async function compressPdf(file, signal) {
  const { PDFDocument, PDFName, PDFRawStream, PDFDict, decodePDFRawStream } = await import("pdf-lib");
  const name = PDFName.of;
  const pdf = await PDFDocument.load(await file.arrayBuffer(), { updateMetadata: false });
  const objects = pdf.context.enumerateIndirectObjects();
  const masks = new Set();
  for (const [, object] of objects) {
    const dict = object instanceof PDFDict ? object : object.dict;
    if (!dict) continue;
    if (dict.has(name("ByteRange")) || dict.lookup(name("Type")) === name("Sig")) return file;
    for (const key of ["SMask", "Mask"]) {
      const mask = dict.get(name(key));
      if (mask) masks.add(mask.toString());
    }
  }
  const images = objects.filter(([ref, object]) => object instanceof PDFRawStream
    && object.dict.lookup(name("Subtype")) === name("Image") && !masks.has(ref.toString()));
  const imageBytes = images.reduce((sum, [, stream]) => sum + stream.contents.length, 0);
  const budget = Math.max(targetBytes / 2, targetBytes - Math.max(0, file.size - imageBytes));
  for (const [ref, stream] of images) {
    signal?.throwIfAborted();
    const dict = stream.dict;
    const lookup = key => dict.lookup(name(key));
    const width = lookup("Width")?.asNumber?.();
    const height = lookup("Height")?.asNumber?.();
    if (!width || !height || width * height > maxPixels || stream.contents.length < 4096) continue;
    if (["SMask", "Mask", "ImageMask", "Decode", "Alternates"].some(key => dict.has(name(key)))) continue;
    const color = lookup("ColorSpace");
    if (color !== name("DeviceGray") && color !== name("DeviceRGB")) continue;
    const filter = lookup("Filter");
    let source;
    try {
      if (filter === name("DCTDecode") && !lookup("DecodeParms")) {
        source = await createImageBitmap(new Blob([stream.contents], { type: "image/jpeg" }), { imageOrientation: "none" });
      } else if (filter === name("FlateDecode") && lookup("BitsPerComponent")?.asNumber?.() === 8
          && (lookup("DecodeParms")?.lookup?.(name("Predictor"))?.asNumber?.() ?? 1) === 1) {
        const channels = color === name("DeviceGray") ? 1 : 3;
        const length = width * height * channels;
        const pixels = decodePDFRawStream(stream).getBytes(length + 1);
        if (pixels.length !== length) continue;
        source = document.createElement("canvas");
        source.width = width;
        source.height = height;
        const ctx = source.getContext("2d");
        const rgba = ctx.createImageData(width, height);
        for (let dest = 0, src = 0; src < length; src += channels, dest += 4) {
          rgba.data[dest] = pixels[src];
          rgba.data[dest + 1] = pixels[src + (channels === 3 ? 1 : 0)];
          rgba.data[dest + 2] = pixels[src + (channels === 3 ? 2 : 0)];
          rgba.data[dest + 3] = 255;
        }
        ctx.putImageData(rgba, 0, 0);
      } else continue;
      if (source.width !== width || source.height !== height) continue;
      const result = await compressImage(source, Math.max(4096, budget * stream.contents.length / imageBytes), signal);
      if (!result || result.blob.size >= stream.contents.length) continue;
      const updated = dict.clone(pdf.context);
      updated.delete(name("DecodeParms"));
      for (const [key, value] of Object.entries({
        Filter: "DCTDecode", ColorSpace: "DeviceRGB", BitsPerComponent: 8,
        Width: result.width, Height: result.height, Length: result.blob.size,
      })) updated.set(name(key), pdf.context.obj(value));
      pdf.context.assign(ref, PDFRawStream.of(updated, new Uint8Array(await result.blob.arrayBuffer())));
    } catch {
      signal?.throwIfAborted();
    } finally {
      if (source?.close) source.close();
      else if (source) source.width = source.height = 1;
    }
  }
  signal?.throwIfAborted();
  const bytes = await pdf.save({ useObjectStreams: true, updateFieldAppearances: false });
  return bytes.byteLength < file.size ? outputFile(new Blob([bytes], { type: "application/pdf" }), file) : file;
}

export async function prepareReportFile(file, { preserveDetail = false, signal } = {}) {
  signal?.throwIfAborted();
  if (preserveDetail || file.size <= targetBytes) return file;
  try {
    if (file.type === "application/pdf" || /\.pdf$/i.test(file.name)) return await compressPdf(file, signal);
    const image = await createImageBitmap(file);
    try {
      const result = await compressImage(image, targetBytes, signal);
      if (result && result.blob.size < file.size) {
        return outputFile(result.blob, file, file.name.replace(/\.[^.]+$/, "") + ".jpg");
      }
    } finally {
      image.close();
    }
  } catch {
    signal?.throwIfAborted();
  }
  return file;
}
