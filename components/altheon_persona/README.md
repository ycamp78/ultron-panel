# altheon_persona

Two wake words, two personalities, one assistant.

| Wake word | Persona | Tone | Typical skin |
|-----------|---------|------|--------------|
| **"Altheon"** | Altheon | cold, precise, commanding | `sentinel_blue` / `amber_override` |
| **"Buddy"** | Buddy | warm, brotherly, encouraging | `buddy_cyan` |

Same brain and capabilities — only the tone, voice, and avatar skin change. The active persona sets the LLM system prompt, so replies actually *sound* different.

> The "Altheon" persona here is an **original cold-AI character** of yours. Skins are your own art; the skin switcher (`altheon_persona_set_skin`) lets you flip looks at runtime.

## Wiring the wake-word engine (ESP-SR / WakeNet)

WakeNet ships fixed wake words, so "Altheon" and "Buddy" need **custom wake-word models** (Espressif provides the training flow) or a multinet command slot. Whatever engine you use, map its detection to a persona and call one function:

```c
// In your WakeNet detection callback:
if (detected_word == WORD_ALTHEON) altheon_persona_on_wake(ALTHEON_PERSONA_ALTHEON);
else if (detected_word == WORD_BUDDY) altheon_persona_on_wake(ALTHEON_PERSONA_BUDDY);
```

`on_wake` sets the persona, applies its skin/voice, and speaks a greeting in that tone. Because the user wants **always-listening**, set `always_listening = true` and keep WakeNet running continuously (no tap-to-talk gate).

## Household recognition — behaves differently with each person

Altheon recognizes who is speaking (face recognition from `altheon_vision`) and adapts both its **tone** and what it's **allowed to do**:

| Role | Behaves like | Capability |
|------|-------------|------------|
| **Primary** (first user) | a brother / best friend — loyal, candid, warm | full access |
| **Partner** (spouse/gf) | the primary, but a secondary user, with light, tasteful charm and playful teasing | full, honors house rules |
| **Child** | a caring, patient parent — age-appropriate, upholds bedtime/limits | no messaging, no security, no private info |
| **Elder** (grandparent) | a kind nurse/carer — clear, patient, health-attentive, quick to get help | assistive; not a doctor, no dosing |
| **Guest/unknown** | polite but guarded | general questions only |

```c
altheon_member_t marco  = { .person_id="marco",  .name="Marco",  .role=ALTHEON_ROLE_PRIMARY };
altheon_member_t giulia = { .person_id="giulia", .name="Giulia", .role=ALTHEON_ROLE_PARTNER };
altheon_persona_add_member(&marco);
altheon_persona_add_member(&giulia);

// vision recognizes a face -> tell persona who's speaking:
altheon_vision_set_presence_cb(on_presence, NULL);
// on_presence() calls altheon_persona_set_speaker(person_id);
```

The system prompt returned by `altheon_persona_system_prompt()` now combines the wake-word tone (Altheon/Buddy) **and** the recognized speaker's relationship, so replies change per person automatically. Gate sensitive tools with `altheon_persona_active_role()` — the example `send_message` tool refuses for Child and Guest.

Two deliberate limits: the **Partner**'s charm stays light and tasteful (never genuinely romantic or relationship-undermining), and the **Child** role keeps everything age-appropriate and defers safety to parents.

### Introducing a guest (face enrollment)

Say *"Altheon, this is Sara, she's a guest"* and Altheon enrolls her face so the camera recognizes her next time:

```c
altheon_persona_introduce("sara", "Sara", ALTHEON_ROLE_GUEST);
// -> registers Sara + calls the enroll_face hook -> altheon_vision_enroll()
//    -> the model captures her face and persists the embedding (NVS/flash)
//    -> she's added to the known set, so she's no longer flagged as an intruder
```

Next time vision sees Sara, `on_presence("sara")` → `altheon_persona_set_speaker("sara")` and Altheon greets her by name. Only the **Primary** or **Partner** can introduce someone (enforced in the `introduce_person` tool), so a stranger can't enroll themselves. Persist the roster with `altheon_persona_member_count()` / `altheon_persona_member_at()` to NVS so it survives reboots.

## Wiring the agent/LLM

Before each LLM turn, pull the active persona's system prompt:

```c
const char *sys = altheon_persona_system_prompt();
// prepend `sys` to your chat request; Altheon vs Buddy tone follows automatically
```

## Defaults you can override

`system_prompt` and `apply_style` are hooks — leave them NULL to use the built-in Altheon/Buddy prompts, or supply your own to customize behavior, voices, and skins per persona.
