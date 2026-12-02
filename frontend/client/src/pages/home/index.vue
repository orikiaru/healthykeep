<template>
  <view>
    <BrandHeader />
    <view class="client-main">
      <view class="auth-panel">
        <text class="auth-title">家庭体检档案</text>
        <navigator class="client-primary" url="/pages/login/index">进入体检档案</navigator>
      </view>
    </view>
  </view>
</template>

<script setup>
import BrandHeader from '../../components/BrandHeader.vue'
</script>
