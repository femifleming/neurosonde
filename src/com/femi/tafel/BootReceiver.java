package com.femi.tafel;

import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;

/** Opens Tafel after boot (Fire OS delivers BOOT_COMPLETED after the first unlock). */
public class BootReceiver extends BroadcastReceiver {
    @Override public void onReceive(Context c, Intent i) {
        if (!c.getSharedPreferences("tafel", Context.MODE_PRIVATE).getBoolean("boot", true)) return;
        Intent h = new Intent(c, HomeActivity.class);
        h.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK);
        c.startActivity(h);
    }
}
