// 域名审核通过并在微信后台配置 request 合法域名后，填入正式 HTTPS 入口。
const serviceOrigin = ''

function apiOrigin() {
  const device = wx.getDeviceInfo ? wx.getDeviceInfo() : wx.getSystemInfoSync()
  const { miniProgram } = wx.getAccountInfoSync()
  if (device.platform === 'devtools' && miniProgram.envVersion === 'develop') {
    return 'https://127.0.0.1:28453'
  }
  return serviceOrigin
}

module.exports = { apiOrigin }
