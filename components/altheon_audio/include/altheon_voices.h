// altheon_voices.h — the ElevenLabs voices a character can speak with.
//
// "My voices" are the owner's own voices in their ElevenLabs account. The rest
// are ElevenLabs Voice Library voices, chosen as native speakers: 3 male and
// 3 female for each of the 12 languages. Every voice runs on the multilingual
// model, so any voice can speak any of the 12 languages; the per-language
// voices just sound native in theirs.
//
// Each character's setting (NVS key el_<character>):
//   "auto"   (default) a native voice for the language being spoken: the first
//            voice of the character's gender, the next one for a second
//            character of the same gender, so no two characters sound alike
//   "openai" the character's OpenAI voice
//   <id>     one fixed voice, e.g. one of "My voices", in every language
// Altheon keeps his own custom voice (el_voice) and Bob his ("bob", made by the
// owner) unless set otherwise.
#pragma once
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif

// One list feeds both the C table and the setup page's options.
// G(label) starts a group; V(lang, gender m|f, name, voice_id).
#define ALTHEON_VOICE_LIST(G, V) \
  G("My voices") \
  V("*", 'm', "Altheon (your voice)", "JItBv0c3SHGKxlTNEGSy") \
  V("*", 'f', "Denisa", "I4sNkypeJT2BEJ9vU2QH") \
  V("*", 'm', "Bob (your voice)", "4x9rHVmxhXN4vFcpLFYv") \
  G("Italiano") \
  V("it", 'm', "MarcoTrox", "W71zT1VwIFFx3mMGH2uZ") \
  V("it", 'm', "GianP", "SpoXt7BywHwFLisCTpQ3") \
  V("it", 'm', "Carlo", "EGmRnOKITANtkDRjvxVq") \
  V("it", 'f', "Chiara", "Dzlw1nIlAqiOOW6J7qo1") \
  V("it", 'f', "Luna", "BZc8d1MPTdZkyGbE9Sin") \
  V("it", 'f', "Violetta", "gfKKsLN1k0oYYN9n2dXX") \
  G("English") \
  V("en", 'm', "Donovan", "DMyrgzQFny3JI1Y1paM5") \
  V("en", 'm', "George (British)", "JBFqnCBsd6RMkjVDRZzb") \
  V("en", 'm', "Wyman", "OF8aycveTXJGiYWzf5IN") \
  V("en", 'f', "Matilda", "vXdn3dxpDdZHARskOYfz") \
  V("en", 'f', "Alice (British)", "Xb7hH8MSUJpSbSDYk0k2") \
  V("en", 'f', "Lily (British)", "pFZP5JQG7iQjIQuC4Bku") \
  G("Français") \
  V("fr", 'm', "Adrien", "TTtB1x9U8PF0Vgf20IAP") \
  V("fr", 'm', "Nova", "BVBq6HVJVdnwOMJOqvy9") \
  V("fr", 'm', "Olivier", "Qrl71rx6Yg8RvyPYRGCQ") \
  V("fr", 'f', "Aurore", "ucMmKRQbfDEYyb2IIGax") \
  V("fr", 'f', "Lucie", "YxrwjAKoUKULGd0g8K9Y") \
  V("fr", 'f', "Claire Estelle", "6vTyAgAT8PncODBcLjRf") \
  G("Español") \
  V("es", 'm', "Fernando", "dlGxemPxFMTY7iXagmOj") \
  V("es", 'm', "Alberto", "l1zE9xgNpUTaQCZzpNJa") \
  V("es", 'm', "Jorge Bernardo", "AE9FatMp9uNveXAV0qp7") \
  V("es", 'f', "Norah", "kcQkGnn0HAT2JRDQ4Ljp") \
  V("es", 'f', "Cristina", "CaJslL1xziwefCeTNzHv") \
  V("es", 'f', "Andrea", "qHkrJuifPpn95wK3rm2A") \
  G("Deutsch") \
  V("de", 'm', "Otto", "FTNCalFNG5bRnkkaP5Ug") \
  V("de", 'm', "Ben", "aTTiK3YzK3dXETpuDE2h") \
  V("de", 'm', "Marek", "VatflTWtrbEh3nBzvwpy") \
  V("de", 'f', "Ava", "AnvlJBAqSLDzEevYr9Ap") \
  V("de", 'f', "Susi", "v3V1d2rk6528UrLKRuy8") \
  V("de", 'f', "Mira", "ejM73v7z5O3dYKKbxtgI") \
  G("Ελληνικά") \
  V("el", 'm', "Christos", "PaZ8laODC1yRxHTPYJFh") \
  V("el", 'm', "Eugene", "5DAtyqt3LGjv9jkjNVFd") \
  V("el", 'm', "Theos", "n0vzWypeCK1NlWPVwhOc") \
  V("el", 'f', "Eleni", "aTP4J5SJLQl74WTSRXKW") \
  V("el", 'f', "Sophia", "7smwXrU3C1PfaspIIUZB") \
  V("el", 'f', "Chrysa", "4hx4668A4ljDTKS4m5oV") \
  G("العربية") \
  V("ar", 'm', "Abdullah", "XdoLPWNt7ytn6BtU4FBf") \
  V("ar", 'm', "Mazen", "rPNcQ53R703tTmtue1AT") \
  V("ar", 'm', "Jeddawi", "yXEnnEln9armDCyhkXcA") \
  V("ar", 'f', "Leen", "AHbaqQt1RVWdzjGu18Q4") \
  V("ar", 'f', "Sara", "jAAHNNqlbAX9iWjJPEtE") \
  V("ar", 'f', "Ghizlane", "u0TsaWvt0v8migutHM3M") \
  G("中文") \
  V("zh", 'm', "Adam Li", "hZTuv9Zqrq4yHYrEmF1r") \
  V("zh", 'm', "Evan Zhao", "MI36FIkp9wRP7cpWKPTl") \
  V("zh", 'm', "Zen", "omWy4HQol8DL9al1zHjw") \
  V("zh", 'f', "Anna Su", "9lHjugDhwqoxA5MhX0az") \
  V("zh", 'f', "ShanShan", "ByhETIclHirOlWnWKhHc") \
  V("zh", 'f', "Stacy", "hkfHEbBvdQFNX4uWHqRF") \
  G("日本語") \
  V("ja", 'm', "Ryo", "kQHIf8858RF2L3fTpeBB") \
  V("ja", 'm', "Kazu", "6dR65qjRApBvJaJdqedQ") \
  V("ja", 'm', "Ishibashi", "Mv8AjrYZCBkdsmDHNwcB") \
  V("ja", 'f', "Kyoko", "4lOQ7A2l7HPuG7UIHiKA") \
  V("ja", 'f', "Sakura", "RBnMinrYKeccY3vaUxlZ") \
  V("ja", 'f', "Morioki", "8EkOjt4xTPGMclNlh1pk") \
  G("Português") \
  V("pt", 'm', "Paulo", "Qrdut83w0Cr152Yb4Xn3") \
  V("pt", 'm', "Lucas Silva", "bgG1t53HXkR6uuQLFmSq") \
  V("pt", 'm', "Will", "CstacWqMhJQlnfLPxRG4") \
  V("pt", 'f', "Raquel", "GDzHdQOi6jjf8zaXhCYD") \
  V("pt", 'f', "Amandinha", "r2fkFV8WAqXq2AqBpgJT") \
  V("pt", 'f', "Aurora", "kgS8SBlHxilRoFFswukl") \
  G("Русский") \
  V("ru", 'm', "Stanislav", "ogi2DyUAKJb7CEdqqvlU") \
  V("ru", 'm', "Alexandr", "txnCCHHGKmYIwrn7HfHQ") \
  V("ru", 'm', "Sergey", "1KPwccYubICCEsI2lBVj") \
  V("ru", 'f', "Mariia", "EDpEYNf6XIeKYRzYcx4I") \
  V("ru", 'f', "Tatiana", "ymDCYd8puC7gYjxIamPt") \
  V("ru", 'f', "Rina", "ycbyWsnf4hqZgdpKHqiU") \
  G("한국어") \
  V("ko", 'm', "Yohan", "4JJwo477JUAx3HV0T7n7") \
  V("ko", 'm', "Chang-wook", "ZJCNdZEjYwkOElxugmW2") \
  V("ko", 'm', "KKC", "PDoCXqBQFGsvfO0hNkEs") \
  V("ko", 'f', "JiYoung", "AW5wrnG1jVizOYY7R1Oo") \
  V("ko", 'f', "Yoori", "Tidwm4B0bzuRBhn59G2P") \
  V("ko", 'f', "Hyerim", "Tmo9d2579FXr2wO9aMqa")

typedef struct { const char *lang; char gender; const char *name; const char *id; } altheon_voice_t;

const altheon_voice_t *altheon_voices_all(size_t *count);
// The slot-th native voice (0 = first) of that gender for a language ("it",
// "en", ...); wraps round; NULL for a language with none.
const char *altheon_voices_pick(const char *lang, char gender, int slot);
// A voice by its name (any case) or its ID; NULL if unknown. IDs not in the
// list are accepted as-is when well formed (any voice the owner may use).
const char *altheon_voices_find(const char *name_or_id);

#ifdef __cplusplus
}
#endif
