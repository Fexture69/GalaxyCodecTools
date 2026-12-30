package net.ryuya_dev.galaxycodectools

import android.app.Application
import com.google.android.material.color.DynamicColors
import com.google.android.material.color.DynamicColorsOptions
import io.github.libxposed.service.XposedService
import io.github.libxposed.service.XposedServiceHelper

class ModuleApplication : Application() {
    override fun onCreate() {
        super.onCreate()
        // Vector からの Binder を受け取る。サービス未接続でも設定画面は利用できる。
        runCatching {
            XposedServiceHelper.registerListener(object : XposedServiceHelper.OnServiceListener {
                override fun onServiceBind(service: XposedService) = Unit
                override fun onServiceDied(service: XposedService) = Unit
            })
        }.getOrDefault(Unit)
        val options = DynamicColorsOptions.Builder()
            .setPrecondition { _, _ -> isMaterialYouEnabled(this) }
            .build()
        DynamicColors.applyToActivitiesIfAvailable(this, options)
    }
}
