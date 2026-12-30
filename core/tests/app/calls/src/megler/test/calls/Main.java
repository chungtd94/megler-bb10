package megler.test.calls;

import android.app.Activity;
import android.content.Intent;
import android.os.Bundle;
import android.util.Log;
import android.widget.TextView;

/*
 * Calls that come in, as a messenger tells of them (Line): one twenty seconds after the start and one twenty seconds after that, each a notification of the category "call" with a full-screen
 * intent, on a channel of high importance, of a service in the foreground -- the app in front, put away, or the screen off, as whoever tries it has it by then. What the log says ("CallCheck: ...") is
 * where the app was as it rang, and which of its ways was taken: the notification itself, Answer, or Decline.
 */
public final class Main extends Activity {
    static boolean front;

    @Override public void onCreate(Bundle state) {
        super.onCreate(state);
        final TextView text = new TextView(this);
        text.setTextSize(22);
        text.setText("Megler call checks: a call in 20 s, and another 20 s later. Put this app away, or switch the screen off.");
        setContentView(text);
        startForegroundService(new Intent(this, Line.class));
    }

    @Override public void onResume() { super.onResume(); front = true; Log.i("CallCheck", "in front"); }
    @Override public void onPause() { front = false; Log.i("CallCheck", "not in front"); super.onPause(); }
}
