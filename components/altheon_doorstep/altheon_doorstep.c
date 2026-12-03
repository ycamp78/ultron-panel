// altheon_doorstep.c — doorstep phrases (12 languages) and decisions.
#include "altheon_doorstep.h"
#include <string.h>
#include <stdio.h>
#include <ctype.h>

typedef struct { const char *lang; const char *t[ALTHEON_DT_MAX]; } door_lang_t;

static const door_lang_t L[] = {
{ "en", {
  "Warning. You are on camera and this is being recorded. I am contacting security and the owner right now. Leave the property immediately.",
  "Warning. You are on camera and this is being recorded. I am contacting the owner right now. Leave the property immediately.",
  "Hello, I'm Altheon, the assistant of this home. Can I help you? Please tell me who you are and the reason for your visit.",
  "Hello, I'm Altheon, the assistant of this home. Thank you for ringing. Who are you, and what is the reason for your visit?",
  "Sorry, I didn't catch that. Could you tell me again why you are here?",
  "Thank you. I've passed your message to the owner. Please wait a moment.",
  "Thank you. I've let the owner know that someone is at the door.",
  "Altheon: visitor at {c}. They said: \"{h}\"",
  "Altheon: someone is at {c} but did not say why.",
  "Altheon ALERT: unknown person at {c} while nobody is home. I played a warning on the camera." } },
{ "it", {
  "Attenzione. Sei ripreso dalle telecamere e tutto viene registrato. Sto contattando la sicurezza e il proprietario in questo momento. Allontanati subito dalla proprietà.",
  "Attenzione. Sei ripreso dalle telecamere e tutto viene registrato. Sto contattando il proprietario in questo momento. Allontanati subito dalla proprietà.",
  "Buongiorno, sono Altheon, l'assistente di questa casa. Posso aiutarla? Mi dica chi è e il motivo della sua visita.",
  "Buongiorno, sono Altheon, l'assistente di questa casa. Grazie per aver suonato. Chi è, e qual è il motivo della sua visita?",
  "Mi scusi, non ho capito. Può ripetermi il motivo per cui è qui?",
  "Grazie. Ho riferito il suo messaggio al proprietario. Attenda un momento, per favore.",
  "Grazie. Ho avvisato il proprietario che c'è qualcuno alla porta.",
  "Altheon: visitatore a {c}. Ha detto: \"{h}\"",
  "Altheon: c'è qualcuno a {c} ma non ha detto il motivo.",
  "Altheon ALLARME: persona sconosciuta a {c} mentre in casa non c'è nessuno. Ho riprodotto un avviso dalla telecamera." } },
{ "fr", {
  "Attention. Vous êtes filmé et tout est enregistré. Je contacte la sécurité et le propriétaire en ce moment même. Quittez immédiatement la propriété.",
  "Attention. Vous êtes filmé et tout est enregistré. Je contacte le propriétaire en ce moment même. Quittez immédiatement la propriété.",
  "Bonjour, je suis Altheon, l'assistant de cette maison. Puis-je vous aider ? Dites-moi qui vous êtes et la raison de votre visite.",
  "Bonjour, je suis Altheon, l'assistant de cette maison. Merci d'avoir sonné. Qui êtes-vous, et quelle est la raison de votre visite ?",
  "Pardon, je n'ai pas compris. Pouvez-vous me redire pourquoi vous êtes là ?",
  "Merci. J'ai transmis votre message au propriétaire. Patientez un instant, s'il vous plaît.",
  "Merci. J'ai prévenu le propriétaire que quelqu'un est à la porte.",
  "Altheon : visiteur à {c}. Il a dit : « {h} »",
  "Altheon : quelqu'un est à {c} mais n'a pas dit pourquoi.",
  "Altheon ALERTE : personne inconnue à {c} alors que personne n'est à la maison. J'ai diffusé un avertissement par la caméra." } },
{ "es", {
  "Atención. Está siendo grabado por las cámaras. Estoy contactando a seguridad y al propietario ahora mismo. Abandone la propiedad inmediatamente.",
  "Atención. Está siendo grabado por las cámaras. Estoy contactando al propietario ahora mismo. Abandone la propiedad inmediatamente.",
  "Hola, soy Altheon, el asistente de esta casa. ¿Puedo ayudarle? Dígame quién es y el motivo de su visita.",
  "Hola, soy Altheon, el asistente de esta casa. Gracias por llamar. ¿Quién es y cuál es el motivo de su visita?",
  "Perdone, no le he entendido. ¿Puede repetirme por qué está aquí?",
  "Gracias. He pasado su mensaje al propietario. Espere un momento, por favor.",
  "Gracias. He avisado al propietario de que hay alguien en la puerta.",
  "Altheon: visita en {c}. Dijo: \"{h}\"",
  "Altheon: hay alguien en {c} pero no dijo el motivo.",
  "Altheon ALERTA: persona desconocida en {c} y no hay nadie en casa. He reproducido un aviso por la cámara." } },
{ "de", {
  "Achtung. Sie werden gefilmt und alles wird aufgezeichnet. Ich verständige gerade den Sicherheitsdienst und den Eigentümer. Verlassen Sie sofort das Grundstück.",
  "Achtung. Sie werden gefilmt und alles wird aufgezeichnet. Ich verständige gerade den Eigentümer. Verlassen Sie sofort das Grundstück.",
  "Hallo, ich bin Altheon, der Assistent dieses Hauses. Kann ich Ihnen helfen? Bitte sagen Sie mir, wer Sie sind und warum Sie hier sind.",
  "Hallo, ich bin Altheon, der Assistent dieses Hauses. Danke fürs Klingeln. Wer sind Sie, und was ist der Grund Ihres Besuchs?",
  "Entschuldigung, das habe ich nicht verstanden. Können Sie mir noch einmal sagen, warum Sie hier sind?",
  "Danke. Ich habe Ihre Nachricht an den Eigentümer weitergegeben. Bitte warten Sie einen Moment.",
  "Danke. Ich habe dem Eigentümer Bescheid gegeben, dass jemand an der Tür ist.",
  "Altheon: Besuch an {c}. Gesagt wurde: \"{h}\"",
  "Altheon: Jemand ist an {c}, hat aber keinen Grund genannt.",
  "Altheon ALARM: unbekannte Person an {c}, während niemand zu Hause ist. Ich habe eine Warnung über die Kamera abgespielt." } },
{ "el", {
  "Προσοχή. Βιντεοσκοπείστε και όλα καταγράφονται. Επικοινωνώ αυτή τη στιγμή με την ασφάλεια και τον ιδιοκτήτη. Απομακρυνθείτε αμέσως από το ακίνητο.",
  "Προσοχή. Βιντεοσκοπείστε και όλα καταγράφονται. Επικοινωνώ αυτή τη στιγμή με τον ιδιοκτήτη. Απομακρυνθείτε αμέσως από το ακίνητο.",
  "Γεια σας, είμαι ο Altheon, ο βοηθός αυτού του σπιτιού. Μπορώ να σας βοηθήσω; Πείτε μου ποιος είστε και τον λόγο της επίσκεψής σας.",
  "Γεια σας, είμαι ο Altheon, ο βοηθός αυτού του σπιτιού. Ευχαριστώ που χτυπήσατε. Ποιος είστε και ποιος είναι ο λόγος της επίσκεψής σας;",
  "Συγγνώμη, δεν κατάλαβα. Μπορείτε να μου πείτε ξανά γιατί είστε εδώ;",
  "Ευχαριστώ. Μετέφερα το μήνυμά σας στον ιδιοκτήτη. Περιμένετε λίγο, παρακαλώ.",
  "Ευχαριστώ. Ενημέρωσα τον ιδιοκτήτη ότι κάποιος είναι στην πόρτα.",
  "Altheon: επισκέπτης στο {c}. Είπε: «{h}»",
  "Altheon: κάποιος είναι στο {c} αλλά δεν είπε τον λόγο.",
  "Altheon ΣΥΝΑΓΕΡΜΟΣ: άγνωστο άτομο στο {c} ενώ δεν είναι κανείς σπίτι. Έπαιξα μια προειδοποίηση από την κάμερα." } },
{ "ar", {
  "تحذير. أنت مصوَّر بالكاميرا وكل شيء يُسجَّل. أنا أتصل بالأمن وبصاحب المنزل الآن. غادر المكان فورًا.",
  "تحذير. أنت مصوَّر بالكاميرا وكل شيء يُسجَّل. أنا أتصل بصاحب المنزل الآن. غادر المكان فورًا.",
  "مرحبًا، أنا ألثيون، مساعد هذا المنزل. هل يمكنني مساعدتك؟ من فضلك أخبرني من أنت وما سبب زيارتك.",
  "مرحبًا، أنا ألثيون، مساعد هذا المنزل. شكرًا لقرعك الجرس. من أنت، وما سبب زيارتك؟",
  "عذرًا، لم أفهم. هل يمكنك أن تخبرني مرة أخرى لماذا أنت هنا؟",
  "شكرًا. لقد أبلغت صاحب المنزل برسالتك. انتظر لحظة من فضلك.",
  "شكرًا. لقد أبلغت صاحب المنزل بوجود شخص عند الباب.",
  "Altheon: زائر عند {c}. قال: \"{h}\"",
  "Altheon: يوجد شخص عند {c} لكنه لم يذكر السبب.",
  "Altheon تنبيه: شخص غير معروف عند {c} ولا يوجد أحد في المنزل. شغّلت تحذيرًا عبر الكاميرا." } },
{ "zh", {
  "警告。您正在被摄像头拍摄，一切都在录像。我正在联系保安和房主。请立即离开。",
  "警告。您正在被摄像头拍摄，一切都在录像。我正在联系房主。请立即离开。",
  "您好，我是Altheon，这个家的助手。有什么可以帮您？请告诉我您是谁，以及来访的原因。",
  "您好，我是Altheon，这个家的助手。谢谢您按门铃。请问您是谁，来访的原因是什么？",
  "抱歉，我没听清。能再告诉我一次您为什么来吗？",
  "谢谢。我已经把您的话转告房主了。请稍等。",
  "谢谢。我已经通知房主有人在门口。",
  "Altheon：{c} 有访客。对方说：“{h}”",
  "Altheon：{c} 有人，但没有说明来意。",
  "Altheon 警报：家中无人时，{c} 出现陌生人。我已通过摄像头播放了警告。" } },
{ "ja", {
  "警告。あなたはカメラで撮影・録画されています。今、警備会社と家主に連絡しています。直ちに敷地から立ち去ってください。",
  "警告。あなたはカメラで撮影・録画されています。今、家主に連絡しています。直ちに敷地から立ち去ってください。",
  "こんにちは、この家のアシスタントのアルテオンです。ご用件は何でしょうか？お名前とご訪問の理由を教えてください。",
  "こんにちは、この家のアシスタントのアルテオンです。チャイムを鳴らしていただきありがとうございます。どちら様で、どのようなご用件でしょうか？",
  "すみません、聞き取れませんでした。もう一度ご用件を教えていただけますか？",
  "ありがとうございます。家主にお伝えしました。少々お待ちください。",
  "ありがとうございます。玄関にどなたかいらしていることを家主に伝えました。",
  "Altheon：{c} に来客です。「{h}」とのことです。",
  "Altheon：{c} に誰かいますが、用件は言いませんでした。",
  "Altheon 警報：留守中に {c} に不明な人物がいます。カメラから警告を流しました。" } },
{ "pt", {
  "Atenção. Você está sendo filmado e tudo está sendo gravado. Estou contatando a segurança e o proprietário agora mesmo. Saia da propriedade imediatamente.",
  "Atenção. Você está sendo filmado e tudo está sendo gravado. Estou contatando o proprietário agora mesmo. Saia da propriedade imediatamente.",
  "Olá, eu sou Altheon, o assistente desta casa. Posso ajudar? Diga-me quem é e o motivo da sua visita.",
  "Olá, eu sou Altheon, o assistente desta casa. Obrigado por tocar a campainha. Quem é, e qual é o motivo da sua visita?",
  "Desculpe, não entendi. Pode me dizer de novo por que está aqui?",
  "Obrigado. Passei sua mensagem ao proprietário. Aguarde um momento, por favor.",
  "Obrigado. Avisei o proprietário que há alguém na porta.",
  "Altheon: visita em {c}. Disse: \"{h}\"",
  "Altheon: há alguém em {c}, mas não disse o motivo.",
  "Altheon ALERTA: pessoa desconhecida em {c} e não há ninguém em casa. Toquei um aviso pela câmera." } },
{ "ru", {
  "Внимание. Вас снимает камера, всё записывается. Я прямо сейчас связываюсь с охраной и владельцем. Немедленно покиньте территорию.",
  "Внимание. Вас снимает камера, всё записывается. Я прямо сейчас связываюсь с владельцем. Немедленно покиньте территорию.",
  "Здравствуйте, я Альтеон, помощник этого дома. Чем могу помочь? Скажите, пожалуйста, кто вы и какова цель вашего визита.",
  "Здравствуйте, я Альтеон, помощник этого дома. Спасибо, что позвонили. Кто вы и какова цель вашего визита?",
  "Извините, я не расслышал. Повторите, пожалуйста, зачем вы пришли?",
  "Спасибо. Я передал ваше сообщение владельцу. Подождите немного, пожалуйста.",
  "Спасибо. Я сообщил владельцу, что у двери кто-то есть.",
  "Altheon: посетитель у {c}. Сказал: «{h}»",
  "Altheon: у {c} кто-то есть, но не сказал зачем.",
  "Altheon ТРЕВОГА: неизвестный человек у {c}, а дома никого нет. Я включил предупреждение через камеру." } },
{ "ko", {
  "경고합니다. 당신은 카메라에 촬영되고 있으며 모두 녹화되고 있습니다. 지금 보안 업체와 집주인에게 연락하고 있습니다. 즉시 이곳을 떠나십시오.",
  "경고합니다. 당신은 카메라에 촬영되고 있으며 모두 녹화되고 있습니다. 지금 집주인에게 연락하고 있습니다. 즉시 이곳을 떠나십시오.",
  "안녕하세요, 저는 이 집의 비서 알테온입니다. 무엇을 도와드릴까요? 누구신지, 방문하신 이유를 말씀해 주세요.",
  "안녕하세요, 저는 이 집의 비서 알테온입니다. 초인종을 눌러 주셔서 감사합니다. 누구신지, 방문하신 이유가 무엇인가요?",
  "죄송합니다, 잘 못 들었습니다. 여기 오신 이유를 다시 말씀해 주시겠어요?",
  "감사합니다. 집주인에게 메시지를 전달했습니다. 잠시만 기다려 주세요.",
  "감사합니다. 문 앞에 누군가 있다고 집주인에게 알렸습니다.",
  "Altheon: {c}에 방문자. \"{h}\"라고 말했습니다.",
  "Altheon: {c}에 누군가 있지만 용건을 말하지 않았습니다.",
  "Altheon 경보: 집에 아무도 없을 때 {c}에 낯선 사람이 있습니다. 카메라로 경고를 재생했습니다." } },
};
#define NL (sizeof L / sizeof L[0])

static const door_lang_t *find_lang(const char *lang) {
    if (lang && lang[0] && lang[1])
        for (size_t i = 0; i < NL; i++)
            if (tolower((unsigned char)lang[0]) == L[i].lang[0] && tolower((unsigned char)lang[1]) == L[i].lang[1]
                && (!lang[2] || lang[2] == '-' || lang[2] == '_')) return &L[i];
    return &L[0];
}

altheon_door_mode_t altheon_door_mode_from_str(const char *s) {
    if (!s) return ALTHEON_DOOR_AUTO;
    if (!strcmp(s, "greet")) return ALTHEON_DOOR_GREET_ALWAYS;
    if (!strcmp(s, "guard")) return ALTHEON_DOOR_GUARD;
    if (!strcmp(s, "off"))   return ALTHEON_DOOR_OFF;
    return ALTHEON_DOOR_AUTO;
}

altheon_door_action_t altheon_door_decide(altheon_door_kind_t kind, altheon_door_mode_t mode, int anyone_home) {
    if (mode == ALTHEON_DOOR_OFF) return ALTHEON_DOOR_IGNORE;
    if (kind == ALTHEON_DOOR_DOORBELL) return ALTHEON_DOOR_GREET;      // someone who rings is a visitor
    if (mode == ALTHEON_DOOR_GUARD) return ALTHEON_DOOR_WARN;
    if (mode == ALTHEON_DOOR_GREET_ALWAYS) return ALTHEON_DOOR_GREET;
    return anyone_home == 0 ? ALTHEON_DOOR_WARN : ALTHEON_DOOR_GREET;  // unknown -> greet, no false alarm
}

const char *altheon_door_text(const char *lang, altheon_door_text_t t) {
    if ((int)t < 0 || t >= ALTHEON_DT_MAX) return "";
    return find_lang(lang)->t[t];
}

int altheon_door_warning(char *out, size_t n, const char *lang, int have_security) {
    if (!out || !n) return -1;
    altheon_door_text_t t = have_security ? ALTHEON_DT_WARN_SECURITY : ALTHEON_DT_WARN_OWNER;
    const door_lang_t *l = find_lang(lang);
    int w = (l == &L[0]) ? snprintf(out, n, "%s", L[0].t[t]) : snprintf(out, n, "%s %s", l->t[t], L[0].t[t]);
    return (w < 0 || (size_t)w >= n) ? -1 : 0;
}

int altheon_door_owner_msg(char *out, size_t n, const char *lang, altheon_door_text_t t,
                           const char *camera, const char *heard) {
    if (!out || !n || t < ALTHEON_DT_OWNER_VISITOR || t > ALTHEON_DT_OWNER_INTRUDER) return -1;
    const char *p = altheon_door_text(lang, t);
    size_t o = 0;
    while (*p && o + 1 < n) {
        const char *ins = NULL; size_t lim = 0;
        if (p[0] == '{' && p[1] == 'c' && p[2] == '}') { ins = camera ? camera : ""; lim = 40; }
        else if (p[0] == '{' && p[1] == 'h' && p[2] == '}') { ins = heard ? heard : ""; lim = 300; }
        if (ins) {
            for (size_t k = 0; ins[k] && k < lim && o + 1 < n; k++)
                out[o++] = (ins[k] == '\n' || ins[k] == '\r') ? ' ' : ins[k];
            p += 3;
        } else out[o++] = *p++;
    }
    out[o] = 0;
    return *p ? -1 : 0;
}

static size_t jesc(char *o, size_t n, size_t at, const char *s) {
    for (; s && *s && at + 7 < n; s++) {
        unsigned char c = (unsigned char)*s;
        if (c == '"' || c == '\\') { o[at++] = '\\'; o[at++] = (char)c; }
        else if (c < 0x20) at += (size_t)snprintf(o + at, n - at, "\\u%04x", c);
        else o[at++] = (char)c;
    }
    o[at] = 0;
    return at;
}

int altheon_door_say_body(char *out, size_t n, const char *camera, const char *text,
                          const char *lang, int listen_s) {
    if (!out || n < 64 || !camera || !*camera) return -1;
    for (const char *q = camera; *q; q++)
        if (!isalnum((unsigned char)*q) && *q != '_' && *q != '-') return -1;
    if (lang) for (const char *q = lang; *q; q++)
        if (!isalnum((unsigned char)*q) && *q != '-' && *q != '_') return -1;
    size_t at = (size_t)snprintf(out, n, "{\"camera\":\"%s\",\"lang\":\"%.5s\",\"text\":\"", camera,
                                 lang && *lang ? lang : "en");
    if (at >= n) return -1;
    at = jesc(out, n, at, text);
    int w = listen_s > 0 ? snprintf(out + at, n - at, "\",\"listen_s\":%d}", listen_s)
                         : snprintf(out + at, n - at, "\"}");
    return (w < 0 || at + (size_t)w >= n) ? -1 : 0;
}
