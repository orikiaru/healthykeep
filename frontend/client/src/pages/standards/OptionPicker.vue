<script setup>
import { computed } from 'vue'
const props = defineProps({ modelValue: String, options: { type: Array, required: true }, disabled: Boolean, label: String })
const emit = defineEmits(['update:modelValue', 'change'])
const index = computed(() => Math.max(0, props.options.findIndex(option => option.value === props.modelValue)))
function choose(event) {
  const next = props.options[Number(event.detail.value)]?.value
  if (next == null || props.disabled) return
  emit('update:modelValue', next)
  emit('change', next)
}
</script>
<template>
  <view class="selector">
    <text v-if="label">{{ label }}</text>
    <picker :range="options" range-key="label" :value="index" :disabled="disabled || !options.length" @change="choose">
      <view class="option">{{ options[index] ? options[index].label : '暂无选项' }}　⌄</view>
    </picker>
  </view>
</template>
<style scoped>
.selector { margin: 9px 0; font-size: 14px; }
.option { box-sizing: border-box; padding: 8px 10px; min-height: 38px; margin-top: 4px; border: 1px solid #acbcb6; border-radius: 4px; color: #172925; background: white; }
</style>
