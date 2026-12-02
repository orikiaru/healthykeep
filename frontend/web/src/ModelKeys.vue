<script setup>
import { ref, watch } from "vue";
import { sealProviderKey } from "../../client/src/services/key-envelope.mjs";

const emit = defineEmits(["change"]);
const props = defineProps({ providers: Array, admin: Boolean, platformApproved: { type: Boolean, default: true }, api: Function });
const provider = ref(props.providers[0] || "");
watch(() => props.providers, routes => {
  if (!routes.includes(provider.value)) provider.value = routes[0] || "";
});
const configured = ref(null), secret = ref(""), message = ref(""), busy = ref(false), gateway = ref(false);
const secure = location.protocol === "https:" && !!crypto.subtle;
const url = () => (gateway.value ? "/api/admin/model-key?provider=" : "/api/account/model-key?provider=") + encodeURIComponent(provider.value);

let revision = 0;
watch([provider, gateway], async ([selected]) => {
  const current = ++revision;
  secret.value = "";
  configured.value = null;
  message.value = "";
  if (!secure || !selected) return;
  try {
    const result = await props.api(url());
    if (revision === current) configured.value = result.configured;
  } catch (error) {
    if (revision === current) message.value = error.message;
  }
}, { immediate: true });

async function save() {
  if (busy.value || !secure) return;
  busy.value = true;
  message.value = "";
  const path = url(), selected = provider.value, isGateway = gateway.value;
  const input = secret.value;
  secret.value = "";
  try {
    const {uploadKey, version} = await props.api(path, {method: "POST"});
    const envelope = sealProviderKey(uploadKey, isGateway ? "gateway:" + selected : selected, input, crypto.getRandomValues(new Uint8Array(12)));
    const result = await props.api(path, {
      method: "PUT", headers: {"Content-Type": "application/json"}, body: JSON.stringify({version, envelope})
    });
    configured.value = result.configured;
    emit("change", selected, configured.value, isGateway);
    message.value = isGateway ? "已保存公共模型密钥" : "已保存个人密钥";
  } catch (error) {
    message.value = error.message;
  } finally {
    busy.value = false;
  }
}

async function revoke() {
  busy.value = true;
  message.value = "";
  secret.value = "";
  try {
    configured.value = (await props.api(url(), {method: "DELETE"})).configured;
    emit("change", provider.value, configured.value, gateway.value);
    message.value = gateway.value ? "已撤销公共模型密钥" : "已撤销个人密钥";
  } catch (error) {
    message.value = error.message;
  } finally {
    busy.value = false;
  }
}
</script>

<template>
  <h1>{{ gateway ? "公共模型密钥" : "个人模型密钥" }}</h1>
  <div v-if="admin">
    <button type="button" class="quiet" :disabled="busy || !gateway" @click="gateway = false">个人模型密钥</button>
    <button type="button" class="quiet" :disabled="busy || gateway" @click="gateway = true">公共模型密钥</button>
  </div>
  <p v-if="gateway">公共模型密钥由平台支付，用于已批准账号的公共额度。</p>
  <p v-if="!secure">请通过 HTTPS 入口管理个人密钥。</p>
  <p v-else-if="!providers.length">当前没有可管理的模型线路。</p>
  <form v-else @submit.prevent="save">
    <label>提供商<select v-model="provider" :disabled="busy">
      <option v-for="item in providers" :key="item" :value="item">{{ item === "GPT" ? "ChatGPT (OpenAI API)" : item }}</option>
    </select></label>
    <p v-if="configured !== null">{{ gateway ? (configured ? "已配置公共模型密钥。" : "尚未配置公共模型密钥。") : configured ? "已配置个人密钥，本线路调用不占平台额度。" : platformApproved ? "当前未配置个人密钥；如果平台提供此线路，调用将使用平台额度。" : "当前未配置个人密钥，公共模型额度未开通；配置个人密钥后可使用该线路。" }}</p>
    <label>{{ gateway ? "公共 API key" : "个人 API key" }}<input v-model="secret" type="password" maxlength="2048" autocomplete="off" spellcheck="false" required :disabled="busy" /></label>
    <button :disabled="busy || !secret || configured === null">保存密钥</button>
    <button v-if="configured" type="button" class="quiet" :disabled="busy" @click="revoke">{{ gateway ? "撤销公共密钥" : "撤销个人密钥" }}</button>
    <p role="status">{{ message }}</p>
  </form>
</template>

<style scoped>
input[type="password"]::-ms-reveal { display: none; }
</style>
