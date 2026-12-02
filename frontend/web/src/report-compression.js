import { PDFDocument, PDFName, PDFRawStream, PDFDict, decodePDFRawStream } from "pdf-lib";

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

async function browserPdfImage({ jpeg, pixels, channels, width, height, budget, signal }) {
  let source;
  try {
    if (jpeg) {
      source = await createImageBitmap(new Blob([jpeg], { type: "image/jpeg" }), { imageOrientation: "none" });
    } else {
      source = document.createElement("canvas");
      source.width = width;
      source.height = height;
      const ctx = source.getContext("2d");
      const rgba = ctx.createImageData(width, height);
      for (let dest = 0, src = 0; src < pixels.length; src += channels, dest += 4) {
        rgba.data[dest] = pixels[src];
        rgba.data[dest + 1] = pixels[src + (channels === 3 ? 1 : 0)];
        rgba.data[dest + 2] = pixels[src + (channels === 3 ? 2 : 0)];
        rgba.data[dest + 3] = 255;
      }
      ctx.putImageData(rgba, 0, 0);
    }
    if (source.width !== width || source.height !== height) return null;
    const image = await compressImage(source, budget, signal);
    if (!image) return null;
    return { bytes: new Uint8Array(await image.blob.arrayBuffer()), width: image.width, height: image.height };
  } finally {
    if (source?.close) source.close();
    else if (source) source.width = source.height = 1;
  }
}

// Preserve page text, coordinates, masks and signed documents across all renderers.
export async function compressPdfBytes(input, encodeImage, { signal, allowFlate = false } = {}) {
  const name = PDFName.of;
  const pdf = await PDFDocument.load(input, { updateMetadata: false });
  const objects = pdf.context.enumerateIndirectObjects();
  const masks = new Set();
  for (const [, object] of objects) {
    const dict = object instanceof PDFDict ? object : object.dict;
    if (!dict) continue;
    if (dict.has(name("ByteRange")) || dict.lookup(name("Type")) === name("Sig")) return null;
    for (const key of ["SMask", "Mask"]) {
      const mask = dict.get(name(key));
      if (mask) masks.add(mask.toString());
    }
  }
  const images = objects.filter(([ref, object]) => object instanceof PDFRawStream
    && object.dict.lookup(name("Subtype")) === name("Image") && !masks.has(ref.toString()));
  const imageBytes = images.reduce((sum, [, stream]) => sum + stream.contents.length, 0);
  const budget = Math.max(targetBytes / 2, targetBytes - Math.max(0, input.byteLength - imageBytes));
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
    try {
      const options = { width, height, budget: Math.max(4096, budget * stream.contents.length / imageBytes), signal };
      const filter = lookup("Filter");
      if (filter === name("DCTDecode") && !lookup("DecodeParms")) {
        options.jpeg = stream.contents;
      } else if (allowFlate && filter === name("FlateDecode") && lookup("BitsPerComponent")?.asNumber?.() === 8
          && (lookup("DecodeParms")?.lookup?.(name("Predictor"))?.asNumber?.() ?? 1) === 1) {
        options.channels = color === name("DeviceGray") ? 1 : 3;
        const length = width * height * options.channels;
        options.pixels = decodePDFRawStream(stream).getBytes(length + 1);
        if (options.pixels.length !== length) continue;
      } else continue;
      const image = await encodeImage(options);
      if (!image || image.bytes.length >= stream.contents.length) continue;
      const updated = dict.clone(pdf.context);
      updated.delete(name("DecodeParms"));
      for (const [key, value] of Object.entries({
        Filter: "DCTDecode", ColorSpace: "DeviceRGB", BitsPerComponent: 8,
        Width: image.width, Height: image.height, Length: image.bytes.length,
      })) updated.set(name(key), pdf.context.obj(value));
      pdf.context.assign(ref, PDFRawStream.of(updated, image.bytes));
    } catch { signal?.throwIfAborted(); }
  }
  signal?.throwIfAborted();
  const bytes = await pdf.save({ useObjectStreams: true, updateFieldAppearances: false });
  return bytes.byteLength < input.byteLength ? bytes : null;
}

export async function prepareReportFile(file, { preserveDetail = false, signal } = {}) {
  signal?.throwIfAborted();
  if (preserveDetail || file.size <= targetBytes) return file;
  try {
    if (file.type === "application/pdf" || /\.pdf$/i.test(file.name)) {
      const bytes = await compressPdfBytes(await file.arrayBuffer(), browserPdfImage, { signal, allowFlate: true });
      return bytes ? outputFile(new Blob([bytes], { type: "application/pdf" }), file) : file;
    }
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
