<script setup>
import { reactive } from 'vue'
import { onLoad } from '@dcloudio/uni-app'
import BrandHeader from '../../components/BrandHeader.vue'
import { backToArchive } from '../../services/navigation.js'
import { request } from '../../services/session.js'
import { capabilityFields, connectionFields, manageRoutes, routeDescription, routeManagerState } from '../../services/model-routes.js'

const state = reactive(routeManagerState())
const { load, edit, save, toggle } = manageRoutes(state, request)
onLoad(load)
</script>

<template>
  <view><BrandHeader /><view class="client-main"><view class="auth-panel">
    <button class="client-quiet" @click="backToArchive">← 返回档案</button>
    <view class="auth-title">模型线路</view>
    <template v-if="state.draft">
      <view class="subtitle">{{ state.creating ? '新增线路' : '编辑线路' }}</view>
      <label><text class="auth-label">线路 ID</text><input class="auth-input" v-model.trim="state.draft.id" :disabled="state.busy || !state.creating" :maxlength="32" /></label>
      <label v-for="field in connectionFields" :key="field.key"><text class="auth-label">{{ field.label }}</text>
        <input class="auth-input" v-model.trim="state.draft[field.key]" :disabled="state.busy" :maxlength="field.url ? 2048 : 255" />
      </label>
      <checkbox-group v-for="field in capabilityFields" :key="field.key" class="option" @change="state.draft[field.key] = !!$event.detail.value.length">
        <label><checkbox :value="field.key" :checked="state.draft[field.key]" :disabled="state.busy" />{{ field.label }}</label>
      </checkbox-group>
      <checkbox-group class="option" @change="state.draft.enabled = !!$event.detail.value.length">
        <label><checkbox value="enabled" :checked="state.draft.enabled" :disabled="state.busy" />启用线路</label>
      </checkbox-group>
      <view class="auth-actions">
        <button class="client-primary" :disabled="state.busy" @click="save">保存线路</button>
        <button class="client-quiet" :disabled="state.busy" @click="state.draft=null; state.error=''">取消</button>
      </view>
    </template>
    <template v-else-if="state.loaded">
      <button class="client-primary" :disabled="state.busy" @click="edit()">新增线路</button>
      <text v-if="!state.routes.length" class="auth-note">暂无模型线路。</text>
      <view v-for="route in state.routes" :key="route.id" class="route-row">
        <text class="subtitle">{{ route.id }}</text>
        <text class="description">{{ routeDescription(route) }}</text>
        <view>
          <button v-if="route.source === 'dynamic'" class="client-quiet" :disabled="state.busy" @click="edit(route)">编辑</button>
          <button class="client-quiet" :disabled="state.busy" @click="toggle(route)">{{ route.enabled ? '停用' : '启用' }}</button>
        </view>
      </view>
    </template>
    <text v-else-if="state.busy" class="auth-note">正在读取模型线路…</text>
    <view v-if="state.error" class="auth-error">{{ state.error }} <button class="client-quiet" :disabled="state.busy" @click="load">重新读取</button></view>
    <text v-if="state.message" class="auth-note">{{ state.message }}</text>
  </view></view></view>
</template>

<style scoped>
.auth-title { margin-top: 16px; }
.subtitle { font-size: 18px; font-weight: 600; }
.route-row { padding: 14px 0; border-bottom: 1px solid #d4dfda; }
.description { display: block; margin: 5px 0; color: #526b60; }
.option { margin-top: 14px; }
</style>
