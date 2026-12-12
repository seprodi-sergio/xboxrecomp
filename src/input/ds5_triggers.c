/**
 * ds5_triggers -- see ds5_triggers.h.
 */
#include "ds5_triggers.h"

#include <string.h>

/* v (0..255 meant), scaled, stepped down to DS5_TRIG_STEP and kept in a
 * byte; anything that was meant to be felt stays at least one step. */
static uint8_t level(double v, double strength)
{
    double x = v * strength;
    int q;

    if (!(x > 0.0))
        return 0;
    if (x > 255.0)
        x = 255.0;
    q = ((int)x / DS5_TRIG_STEP) * DS5_TRIG_STEP;
    return (uint8_t)(q ? q : DS5_TRIG_STEP);
}

static double unit(double v)
{
    return v > 0.0 ? (v < 1.0 ? v : 1.0) : 0.0;
}

static void off(uint8_t e[11])
{
    memset(e, 0, 11);
    e[0] = 0x05;
}

static void resist(uint8_t e[11], uint8_t force)
{
    memset(e, 0, 11);
    if (!force) {
        e[0] = 0x05;
        return;
    }
    e[0] = 0x01;
    e[1] = 0;                           /* from the top of the travel */
    e[2] = force;
}

static void vibrate(uint8_t e[11], uint8_t hz, uint8_t amp)
{
    memset(e, 0, 11);
    if (!amp) {
        e[0] = 0x05;
        return;
    }
    e[0] = 0x06;
    e[1] = hz;
    e[2] = amp;
    e[3] = 0;                           /* from the top of the travel */
}

void xbox_Ds5TriggersOff(xbox_ds5_triggers *t)
{
    off(t->right);
    off(t->left);
}

/* The trigger e was making a vibration of hz before. */
static int was(const uint8_t *e, int hz)
{
    return e && e[0] == 0x06 && e[1] == hz;
}

void xbox_Ds5TriggersPlan(const xbox_ds5_trigger_in *in, const xbox_ds5_triggers *prev,
                          xbox_ds5_triggers *t)
{
    double s = in->strength > 0.0 ? (in->strength < 2.0 ? in->strength : 2.0) : 0.0;
    double engine = unit(in->engine), boost = unit(in->boost);
    double skid = unit(in->skid), impact = unit(in->impact), brake = unit(in->brake);
    const uint8_t *pr = prev ? prev->right : NULL, *pl = prev ? prev->left : NULL;
    int knock, buzz, judder;

    xbox_Ds5TriggersOff(t);
    if (in->muted || s <= 0.0 || !(in->engine_db >= DS5_TRIG_ENGINE_ON_DB))
        return;
    knock = impact >= (was(pr, DS5_TRIG_IMPACT_HZ) ? DS5_TRIG_IMPACT_OFF : DS5_TRIG_IMPACT_ON);
    if (knock) {
        uint8_t a = level(160.0 + 95.0 * (impact - DS5_TRIG_IMPACT_OFF) / (1.0 - DS5_TRIG_IMPACT_OFF), s);
        vibrate(t->right, DS5_TRIG_IMPACT_HZ, a);
        vibrate(t->left, DS5_TRIG_IMPACT_HZ, a);
        return;
    }
    buzz = boost >= (was(pr, DS5_TRIG_BOOST_HZ) ? DS5_TRIG_BOOST_OFF : DS5_TRIG_BOOST_ON);
    if (buzz)
        vibrate(t->right, DS5_TRIG_BOOST_HZ,
                level(70.0 + 150.0 * (boost - DS5_TRIG_BOOST_OFF) / (1.0 - DS5_TRIG_BOOST_OFF), s));
    else
        resist(t->right, level(DS5_TRIG_R2_BASE + DS5_TRIG_R2_SPAN * engine, s));
    judder = brake >= DS5_TRIG_BRAKE_ON
             && skid >= (was(pl, DS5_TRIG_SKID_HZ) ? DS5_TRIG_SKID_OFF : DS5_TRIG_SKID_ON);
    if (judder)
        vibrate(t->left, DS5_TRIG_SKID_HZ,
                level(80.0 + 150.0 * (skid - DS5_TRIG_SKID_OFF) / (1.0 - DS5_TRIG_SKID_OFF), s));
    else
        resist(t->left, level(DS5_TRIG_L2_BASE + DS5_TRIG_L2_SPAN * engine, s));
}

void xbox_Ds5TriggersPayload(const xbox_ds5_triggers *t, uint8_t payload[DS5_TRIG_PAYLOAD])
{
    memset(payload, 0, DS5_TRIG_PAYLOAD);
    payload[0] = DS5_TRIG_ENABLE;
    memcpy(&payload[DS5_TRIG_RIGHT_AT], t->right, 11);
    memcpy(&payload[DS5_TRIG_LEFT_AT], t->left, 11);
}
