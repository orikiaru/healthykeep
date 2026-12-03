<script setup>
import { onMounted, reactive } from 'vue'
import { capabilityFields, connectionFields, manageRoutes, routeDescription, routeManagerState } from '../../client/src/services/model-routes.js'

const props = defineProps({ api: Function })
const emit = defineEmits(['change'])
const state = reactive(routeManagerState())
const { load, edit, save, toggle } = manageRoutes(state, (path, body, method) =>
  body === undefined ? props.api(path) : props.api(path, {
    method, headers: { 'Content-Type': 'application/json' }, body: JSON.stringify(body),
  }), () => emit('change'))
onMounted(load)
</script>

<template>
  <div class="route-manager">
    <h1>模型线路</h1>
    <template v-if="state.draft">
      <h2>{{ state.creating ? '新增线路' : '编辑线路' }}</h2>
      <form @submit.prevent="save">
        <fieldset :disabled="state.busy">
          <label>线路 ID<input v-model.trim="state.draft.id" :disabled="!state.creating" maxlength="32" required /></label>
          <label v-for="field in connectionFields" :key="field.key">{{ field.label }}
            <input v-model.trim="state.draft[field.key]" :type="field.url ? 'url' : 'text'" :maxlength="field.url ? 2048 : 255" required />
          </label>
          <div class="route-options">
            <label v-for="field in capabilityFields" :key="field.key"><input v-model="state.draft[field.key]" type="checkbox" />{{ field.label }}</label>
            <label><input v-model="state.draft.enabled" type="checkbox" />启用线路</label>
          </div>
          <button>保存线路</button>
          <button type="button" class="quiet" @click="state.draft = null; state.error = ''">取消</button>
        </fieldset>
      </form>
    </template>
    <template v-else-if="state.loaded">
      <button type="button" :disabled="state.busy" @click="edit()">新增线路</button>
      <p v-if="!state.routes.length">暂无模型线路。</p>
      <article v-for="route in state.routes" :key="route.id" class="route-row">
        <div><strong>{{ route.id }}</strong><p>{{ routeDescription(route) }}</p></div>
        <div>
          <button v-if="route.source === 'dynamic'" type="button" class="quiet" :disabled="state.busy" @click="edit(route)">编辑</button>
          <button type="button" class="quiet" :disabled="state.busy" @click="toggle(route)">{{ route.enabled ? '停用' : '启用' }}</button>
        </div>
      </article>
    </template>
    <p v-else-if="state.busy">正在读取模型线路…</p>
    <p v-if="state.error" role="alert">{{ state.error }} <button type="button" class="quiet" :disabled="state.busy" @click="load">重新读取</button></p>
    <p v-if="state.message" role="status">{{ state.message }}</p>
  </div>
</template>

<style scoped>
.route-manager form { padding: 0; border: 0; width: 100%; }
.route-manager fieldset { padding: 0; border: 0; min-width: 0; }
.route-manager input:not([type=checkbox]) { display: block; width: 100%; box-sizing: border-box; margin-top: 4px; }
.route-options, .route-row { display: flex; flex-wrap: wrap; gap: 14px; align-items: center; }
.route-row { justify-content: space-between; border-bottom: 1px solid #d4dfda; padding: 12px 0; }
.route-row p { margin: 4px 0 0; color: #526b60; }
</style>
