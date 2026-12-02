export async function readRecognition(response, onProgress) {
  const reader = response.body.getReader();
  const decoder = new TextDecoder();
  let pending = "";
  try {
    for (;;) {
      const { value, done } = await reader.read();
      pending += decoder.decode(value, {stream: !done});
      let boundary;
      while ((boundary = /\r?\n\r?\n/.exec(pending))) {
        const block = pending.slice(0, boundary.index);
        pending = pending.slice(boundary.index + boundary[0].length);
        let event = "";
        const lines = [];
        for (const line of block.split(/\r?\n/)) {
          if (line.startsWith("event:")) event = line.slice(6).trim();
          if (line.startsWith("data:")) lines.push(line.slice(5).trimStart());
        }
        if (!lines.length) continue;
        const data = JSON.parse(lines.join("\n"));
        if (event === "progress") onProgress(data);
        if (event === "result") return data;
        if (event === "error") {
          let message = data.message || "识别失败";
          try {
            const parsed = JSON.parse(message);
            message = parsed.error?.message || parsed.message || message;
          } catch {}
          throw Error((data.parallel ? "前两轮并行识别：" : data.round ? "第 " + data.round + " 轮：" : "") + message);
        }
      }
      if (done) throw Error("识别连接已结束，未收到完整结果。");
    }
  } finally {
    await reader.cancel().catch(() => {});
    reader.releaseLock();
  }
}
