import { apiStorageKey } from "../../client/src/services/origin.mjs";

const storageKey = apiStorageKey("healthykeep.remember");
const dbName = apiStorageKey("healthykeep.credentials");
function openDb() {
  return new Promise((resolve, reject) => {
    const request = indexedDB.open(dbName, 1);
    request.onupgradeneeded = () =>
      request.result.createObjectStore("credentials");
    request.onsuccess = () => resolve(request.result);
    request.onerror = () => reject(request.error);
    request.onblocked = () => reject(Error("本地凭据库不可用"));
  });
}
async function storeRecord(record, slot = "saved") {
  const db = await openDb();
  try {
    await new Promise((resolve, reject) => {
      const tx = db.transaction("credentials", "readwrite");
      if (record) tx.objectStore("credentials").put(record, slot);
      else tx.objectStore("credentials").delete(slot);
      tx.oncomplete = resolve;
      tx.onabort = tx.onerror = () => reject(tx.error || Error("保存失败"));
    });
  } finally {
    db.close();
  }
}
async function loadRecord(slot = "saved") {
  const db = await openDb();
  try {
    return await new Promise((resolve, reject) => {
      const tx = db.transaction("credentials", "readonly");
      const request = tx.objectStore("credentials").get(slot);
      request.onsuccess = () => resolve(request.result);
      request.onerror = () => reject(request.error);
    });
  } finally {
    db.close();
  }
}
function setPreference(mode, username) {
  if (mode === "none") localStorage.removeItem(storageKey);
  else localStorage.setItem(storageKey, JSON.stringify({ mode, username }));
}
export async function saveRemembered(mode, username, password) {
  // Gate any previous ciphertext before attempting to replace it.
  try {
    setPreference(mode === "none" ? "none" : "account", username);
  } catch {
    return "无法保存账号，浏览器存储不可用。";
  }
  if (mode !== "both") {
    try {
      await storeRecord(null);
    } catch {
      /* The preference prevents old ciphertext from being loaded. */
    }
    return "";
  }
  try {
    if (!globalThis.crypto?.subtle) throw Error("Web Crypto 不可用");
    const key = await crypto.subtle.generateKey(
      { name: "AES-GCM", length: 256 },
      false,
      ["encrypt", "decrypt"],
    );
    const iv = crypto.getRandomValues(new Uint8Array(12));
    const ciphertext = await crypto.subtle.encrypt(
      { name: "AES-GCM", iv },
      key,
      new TextEncoder().encode(password),
    );
    await storeRecord({ key, iv, ciphertext });
    setPreference("both", username);
    return "";
  } catch {
    try {
      await storeRecord(null);
    } catch {}
    try {
      setPreference("account", username);
    } catch {}
    return "无法安全保存密码，已尝试只保存账号。";
  }
}
export async function loadRemembered() {
  let saved;
  try {
    saved = JSON.parse(localStorage.getItem(storageKey) || "null");
  } catch {
    return {
      mode: "account",
      username: "",
      password: "",
      warning: "无法读取已保存的账号。",
    };
  }
  if (
    !saved ||
    !["account", "both"].includes(saved.mode) ||
    typeof saved.username !== "string"
  )
    return { mode: "account", username: "", password: "" };
  if (saved.mode === "account") return { ...saved, password: "" };
  try {
    const record = await loadRecord();
    if (!record?.key || !record.iv || !record.ciphertext)
      throw Error("凭据缺失");
    const plain = await crypto.subtle.decrypt(
      { name: "AES-GCM", iv: record.iv },
      record.key,
      record.ciphertext,
    );
    return { ...saved, password: new TextDecoder().decode(plain) };
  } catch {
    try {
      setPreference("account", saved.username);
      await storeRecord(null);
    } catch {}
    return {
      mode: "account",
      username: saved.username,
      password: "",
      warning: "无法读取已保存密码，已降级为只记账号。",
    };
  }
}
export async function clearRememberedPassword(username) {
  try {
    const saved = JSON.parse(localStorage.getItem(storageKey) || "null");
    if (saved?.mode === "both") setPreference("account", username);
  } catch {}
  try {
    await storeRecord(null);
  } catch {}
}

export async function saveToken(token) {
  try {
    if (!globalThis.crypto?.subtle) {
      await storeRecord({ token }, "token");
      return "";
    }
    const key = await crypto.subtle.generateKey(
      { name: "AES-GCM", length: 256 },
      false,
      ["encrypt", "decrypt"],
    );
    const iv = crypto.getRandomValues(new Uint8Array(12));
    const ciphertext = await crypto.subtle.encrypt(
      { name: "AES-GCM", iv },
      key,
      new TextEncoder().encode(token),
    );
    await storeRecord({ key, iv, ciphertext }, "token");
    return "";
  } catch {
    try {
      await storeRecord(null, "token");
    } catch {}
    return "无法安全保存登录状态，关闭页面后需要重新登录。";
  }
}
export async function loadToken() {
  try {
    const record = await loadRecord("token");
    if (!record) return "";
    if (!globalThis.crypto?.subtle && typeof record.token === "string") return record.token;
    const plain = await crypto.subtle.decrypt(
      { name: "AES-GCM", iv: record.iv },
      record.key,
      record.ciphertext,
    );
    return new TextDecoder().decode(plain);
  } catch {
    return "";
  }
}
export async function clearToken() {
  try {
    await storeRecord(null, "token");
    return true;
  } catch {
    return false;
  }
}
