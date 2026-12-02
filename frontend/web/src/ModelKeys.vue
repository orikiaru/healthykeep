<script setup>
import { ref, watch } from "vue";

const emit = defineEmits(["change"]);
const props = defineProps({ providers: Array, api: Function });
const provider = ref(props.providers[0] || "GPT");
const keyProviders = () => [...new Set([...props.providers, "GPT"])];
const configured = ref(null), secret = ref(""), message = ref(""), busy = ref(false);
const secure = location.protocol === "https:" && !!crypto.subtle;
const url = () => "/api/account/model-key?provider=" + encodeURIComponent(provider.value);
const hex = bytes => Array.from(bytes, byte => byte.toString(16).padStart(2, "0")).join("");

watch(provider, async selected => {
  secret.value = "";
  configured.value = null;
  message.value = "";
  if (!secure || !selected) return;
  try {
    const result = await props.api(url());
    if (provider.value === selected) configured.value = result.configured;
  } catch (error) {
    if (provider.value === selected) message.value = error.message;
  }
}, { immediate: true });

async function save() {
  if (busy.value || !secure) return;
  busy.value = true;
  message.value = "";
  const path = url();
  const bytes = new TextEncoder().encode(secret.value);
  secret.value = "";
  try {
    const {uploadKey, version} = await props.api(path, {method: "POST"});
    const raw = Uint8Array.from(uploadKey.match(/../g), pair => parseInt(pair, 16));
    const key = await crypto.subtle.importKey("raw", raw, "AES-GCM", false, ["encrypt"]);
    raw.fill(0);
    const iv = crypto.getRandomValues(new Uint8Array(12));
    const encrypted = new Uint8Array(await crypto.subtle.encrypt(
      {name: "AES-GCM", iv, additionalData: new TextEncoder().encode(provider.value)}, key, bytes
    ));
    const envelope = hex(iv) + hex(encrypted.slice(-16)) + hex(encrypted.slice(0, -16));
    const result = await props.api(path, {
      method: "PUT", headers: {"Content-Type": "application/json"}, body: JSON.stringify({version, envelope})
    });
    configured.value = result.configured;
    emit("change", provider.value, configured.value);
    message.value = "已保存个人密钥";
  } catch (error) {
    message.value = error.message;
  } finally {
    bytes.fill(0);
    busy.value = false;
  }
}

async function revoke() {
  busy.value = true;
  message.value = "";
  secret.value = "";
  try {
    configured.value = (await props.api(url(), {method: "DELETE"})).configured;
    emit("change", provider.value, configured.value);
    message.value = "已撤销个人密钥";
  } catch (error) {
    message.value = error.message;
  } finally {
    busy.value = false;
  }
}
</script>

<template>
  <h1>个人模型密钥</h1>
  <p v-if="!secure">请通过 HTTPS 入口管理个人密钥。</p>
  <form v-else @submit.prevent="save">
    <label>提供商<select v-model="provider" :disabled="busy">
      <option v-for="item in keyProviders()" :key="item" :value="item">{{ item === "GPT" ? "ChatGPT (OpenAI API)" : item }}</option>
    </select></label>
    <p v-if="configured !== null">{{ configured ? "已配置个人密钥，本线路调用不占平台额度。" : "当前未配置个人密钥；如果平台提供此线路，调用将使用平台额度。" }}</p>
    <label>个人 API key<input v-model="secret" type="password" maxlength="2048" autocomplete="off" spellcheck="false" required :disabled="busy" /></label>
    <button :disabled="busy || !secret || configured === null">保存密钥</button>
    <button v-if="configured" type="button" class="quiet" :disabled="busy" @click="revoke">撤销个人密钥</button>
    <p role="status">{{ message }}</p>
  </form>
</template>

<style scoped>
input[type="password"]::-ms-reveal { display: none; }
</style>
