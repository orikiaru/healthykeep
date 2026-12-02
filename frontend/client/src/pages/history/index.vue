<template>
  <view><BrandHeader /><view class="client-main"><HistoryView @back="backToArchive" /></view></view>
</template>

<script setup>
import BrandHeader from '../../components/BrandHeader.vue'
import HistoryView from '../archive/HistoryView.vue'
import { backToArchive } from '../../services/navigation.js'
</script>
