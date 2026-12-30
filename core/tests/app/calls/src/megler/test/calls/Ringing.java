package megler.test.calls;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.util.Log;
import android.widget.TextView;

/** What a call's full-screen intent opens, and its Answer. */
public final class Ringing extends Activity {
    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        final TextView text = new TextView(this);
        text.setTextSize(28);
        text.setText("The call");
        setContentView(text);
        say(getIntent());
    }

    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); say(i); }
    @Override public void onResume() { super.onResume(); Log.i("CallCheck", "the call's page in front"); }

    private void say(Intent i) {
        Log.i("CallCheck", "opened by " + i.getAction());
        startService(new Intent(this, Line.class).setAction("over"));
    }
}
