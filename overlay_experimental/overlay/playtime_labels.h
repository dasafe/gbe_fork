#pragma once

// Same ordering as the overlay language list.
struct PlaytimeLabels {
    const char *active, *paused, *sessions, *last, *duration, *error;
};

inline constexpr PlaytimeLabels playtime_labels[] = {
    {"Active", "In background", "Sessions", "Previous session", "Duration", "Playtime could not be saved"},
    {u8"نشط", u8"في الخلفية", u8"الجلسات", u8"الجلسة السابقة", u8"المدة", u8"تعذر حفظ الوقت"},
    {u8"Активно", u8"На заден план", u8"Сесии", u8"Предишна сесия", u8"Времетраене", u8"Грешка при запис"},
    {u8"活动时间", u8"后台", u8"游戏次数", u8"上次游戏", u8"时长", u8"无法保存游戏时间"},
    {u8"活動時間", u8"背景", u8"遊戲次數", u8"上次遊戲", u8"時長", u8"無法儲存遊戲時間"},
    {u8"Aktivní", u8"Na pozadí", u8"Relace", u8"Poslední relace", u8"Délka", u8"Čas se nepodařilo uložit"},
    {"Aktiv", "I baggrunden", "Sessioner", "Forrige session", "Varighed", "Kunne ikke gemme spilletid"},
    {"Actief", "Op de achtergrond", "Sessies", "Vorige sessie", "Duur", "Speeltijd niet opgeslagen"},
    {"Aktiivinen", "Taustalla", "Pelikerrat", "Edellinen pelikerta", "Kesto", "Peliaikaa ei voitu tallentaa"},
    {"Actif", u8"En arrière-plan", "Sessions", u8"Session précédente", u8"Durée", u8"Temps de jeu non enregistré"},
    {"Aktiv", "Im Hintergrund", "Sitzungen", "Letzte Sitzung", "Dauer", "Spielzeit konnte nicht gespeichert werden"},
    {u8"Ενεργός χρόνος", u8"Στο παρασκήνιο", u8"Συνεδρίες", u8"Προηγούμενη συνεδρία", u8"Διάρκεια", u8"Αποτυχία αποθήκευσης χρόνου"},
    {u8"Aktív", u8"Háttérben", u8"Játékmenetek", u8"Előző játékmenet", u8"Időtartam", u8"Nem sikerült menteni a játékidőt"},
    {"Attivo", "In background", "Sessioni", "Sessione precedente", "Durata", "Tempo di gioco non salvato"},
    {u8"プレイ中", u8"バックグラウンド", u8"セッション数", u8"前回のプレイ", u8"プレイ時間", u8"プレイ時間を保存できませんでした"},
    {u8"활성", u8"백그라운드", u8"세션 수", u8"이전 세션", u8"시간", u8"플레이 시간을 저장할 수 없습니다"},
    {"Aktiv", "I bakgrunnen", u8"Økter", u8"Forrige økt", "Varighet", "Kunne ikke lagre spilletid"},
    {"Aktywnie", "W tle", "Sesje", "Poprzednia sesja", "Czas trwania", u8"Nie udało się zapisać czasu gry"},
    {"Ativo", "Em segundo plano", u8"Sessões", u8"Sessão anterior", u8"Duração", u8"Não foi possível guardar o tempo de jogo"},
    {"Ativo", "Em segundo plano", u8"Sessões", u8"Sessão anterior", u8"Duração", u8"Não foi possível salvar o tempo de jogo"},
    {"Activ", u8"În fundal", "Sesiuni", u8"Sesiunea anterioară", u8"Durată", "Timpul de joc nu a putut fi salvat"},
    {u8"Активно", u8"В фоне", u8"Сеансы", u8"Предыдущий сеанс", u8"Длительность", u8"Не удалось сохранить время игры"},
    {"En juego", "En segundo plano", "Sesiones", u8"Sesión anterior", u8"Duración", "No se pudo guardar el tiempo de juego"},
    {"En juego", "En segundo plano", "Sesiones", u8"Sesión anterior", u8"Duración", "No se pudo guardar el tiempo de juego"},
    {"Aktiv", "I bakgrunden", "Sessioner", u8"Föregående session", u8"Längd", "Kunde inte spara speltiden"},
    {u8"เล่นอยู่", u8"เบื้องหลัง", u8"จำนวนครั้ง", u8"ครั้งก่อน", u8"ระยะเวลา", u8"บันทึกเวลาเล่นไม่ได้"},
    {"Aktif", "Arka planda", "Oturumlar", u8"Önceki oturum", u8"Süre", u8"Oyun süresi kaydedilemedi"},
    {u8"Активно", u8"У фоні", u8"Сеанси", u8"Попередній сеанс", u8"Тривалість", u8"Не вдалося зберегти час гри"},
    {u8"Đang chơi", u8"Chạy nền", u8"Số phiên", u8"Phiên trước", u8"Thời lượng", u8"Không thể lưu thời gian chơi"},
    {"Aktivno", "U pozadini", "Sesije", "Prethodna sesija", "Trajanje", "Vrijeme igre nije spremljeno"},
    {"Aktif", "Di latar belakang", "Sesi", "Sesi sebelumnya", "Durasi", "Waktu bermain gagal disimpan"},
};
