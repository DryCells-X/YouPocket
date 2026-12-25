/* lang.h - teks YouPocket (simpan sebagai UTF-8) */
#ifndef LANG_H
#define LANG_H

enum { LANG_EN, LANG_ID, LANG_RU, LANG_DE, LANG_JA, LANG_COUNT };

/* ID, English, Indonesia, Русский, Deutsch, 日本語 */
#define TEXTS(X) \
X(LANGUAGE, "Language", "Bahasa", "Язык", "Sprache", "言語") \
X(HOME, "Home", "Beranda", "Главная", "Startseite", "ホーム") \
X(SEARCH, "Search video", "Cari video", "Поиск видео", "Video suchen", "動画を検索") \
X(SETTINGS, "Settings", "Pengaturan", "Настройки", "Einstellungen", "設定") \
X(HISTORY, "History", "Riwayat", "История", "Verlauf", "履歴") \
X(MUSIC, "Music", "Musik", "Музыка", "Musik", "音楽") \
X(GAMING, "Gaming", "Gaming", "Игры", "Gaming", "ゲーム") \
X(EXIT, "Exit", "Keluar", "Выход", "Beenden", "終了") \
X(PLAY, "Play", "Putar", "Смотреть", "Abspielen", "再生") \
X(MENU, "Menu", "Menu", "Меню", "Menü", "メニュー") \
X(REFRESH, "Refresh", "Saran baru", "Обновить", "Neu laden", "更新") \
X(BACK, "Back", "Kembali", "Назад", "Zurück", "戻る") \
X(TYPE, "Type", "Ketik", "Ввод", "Tippen", "入力") \
X(DELETE, "Delete", "Hapus", "Стереть", "Löschen", "削除") \
X(SPACE, "Space", "Spasi", "Пробел", "Leertaste", "空白") \
X(SEARCHING, "Searching...", "Mencari...", "Поиск...", "Suche läuft...", "検索中...") \
X(LOADING, "Loading video...", "Memuat video...", "Загрузка...", "Video lädt...", "読み込み中...") \
X(NO_RESULTS, "No results", "Tidak ada hasil", "Ничего не найдено", "Keine Ergebnisse", "結果がありません") \
X(NO_SERVER, "Cannot reach server", "Server tidak bisa dihubungi", "Сервер недоступен", "Server nicht erreichbar", "サーバーに接続できません") \
X(PLAY_FAILED, "Video failed to play", "Video gagal diputar", "Ошибка воспроизведения", "Wiedergabe fehlgeschlagen", "再生できませんでした") \
X(ACCOUNT, "Account", "Akun", "Аккаунт", "Konto", "アカウント") \
X(COOKIE_CHECK, "Check cookies", "Cek cookies", "Проверить cookies", "Cookies prüfen", "Cookieを確認") \
X(COOKIE_IMPORT, "Import cookies", "Impor cookies", "Импорт cookies", "Cookies importieren", "Cookieを読み込む") \
X(COOKIE_DELETE, "Delete cookies", "Hapus cookies", "Удалить cookies", "Cookies löschen", "Cookieを削除") \
X(RESUME, "Resume", "Lanjutkan", "Продолжить", "Fortsetzen", "続きから") \
X(RESTART, "Start over", "Dari awal", "Сначала", "Von vorn", "最初から") \
X(QUALITY, "Default quality", "Kualitas awal", "Качество", "Standardqualität", "初期画質") \
X(NORMAL, "Normal", "Normal", "Обычное", "Normal", "標準") \
X(SAVER, "Data saver", "Hemat", "Экономия", "Datensparen", "節約") \
X(AUTOPLAY, "Autoplay", "Putar otomatis", "Автовоспроизведение", "Autoplay", "自動再生") \
X(ON, "On", "Nyala", "Вкл", "An", "オン") \
X(OFF, "Off", "Mati", "Выкл", "Aus", "オフ") \
X(FAVORITES, "Favorites", "Favorit", "Избранное", "Favoriten", "お気に入り") \
X(FOR_YOU, "For You", "Untukmu", "Для вас", "Für dich", "おすすめ") \
X(PL_MUSIC, "Playlists", "Playlist Musik", "Плейлисты", "Playlists", "プレイリスト") \
X(DL_TAB, "Download", "Download", "Загрузки", "Downloads", "ダウンロード") \
X(QUEUE_TAB, "Queue", "Antrean", "Очередь", "Warteschlange", "再生待ち") \
X(LIVE_TAB, "Live", "Live", "Эфир", "Live", "ライブ") \
X(OPTIONS_BTN, "Options", "Opsi", "Опции", "Optionen", "オプション") \
X(SAVE_BTN, "Save", "Simpan", "Сохранить", "Merken", "保存") \
X(SAVED_OK, "Saved", "Tersimpan", "Сохранено", "Gespeichert", "保存しました") \
X(REMOVED_OK, "Removed", "Dihapus", "Удалено", "Entfernt", "削除しました") \
X(TO_MUSIC, "Move to Music / Video", "Pindahkan ke Musik / Video", "В музыку / видео", "Zu Musik / Video", "音楽／動画へ移動") \
X(IN_MUSIC, "Now in Music", "Dipindah ke Musik", "Теперь в музыке", "Jetzt bei Musik", "音楽に移動") \
X(IN_VIDEO, "Now in Videos", "Dipindah ke Video", "Теперь в видео", "Jetzt bei Videos", "動画に移動") \
X(PLAY_ALL, "Play all", "Putar semua", "Играть всё", "Alle abspielen", "すべて再生") \
X(SHUFFLE, "Shuffle", "Acak", "Перемешать", "Zufällig", "シャッフル") \
X(EMPTY_TAB, "Nothing here yet", "Belum ada isinya", "Пока пусто", "Noch nichts hier", "まだありません") \
X(SKIP, "Skip step", "Lompat", "Перемотка", "Sprungweite", "スキップ間隔") \
X(SLEEP, "Sleep timer", "Timer tidur", "Таймер сна", "Sleeptimer", "スリープタイマー") \
X(MINUTES, "min", "menit", "мин", "Min.", "分") \
X(THEME, "Theme", "Tema", "Цвет темы", "Designfarbe", "テーマカラー") \
X(BLUE, "Blue", "Biru", "Синий", "Blau", "青") \
X(RED, "Red", "Merah", "Красный", "Rot", "赤") \
X(GREEN, "Green", "Hijau", "Зелёный", "Grün", "緑") \
X(PURPLE, "Purple", "Ungu", "Фиолетовый", "Lila", "紫") \
X(SEARCH_HISTORY, "Search history", "Riwayat pencarian", "История поиска", "Suchverlauf", "検索履歴") \
X(CLEAR_HISTORY, "Clear history", "Hapus riwayat", "Очистить историю", "Verlauf löschen", "履歴を消去") \
X(UPDATE, "Update yt-dlp", "Perbarui yt-dlp", "Обновить yt-dlp", "yt-dlp aktualisieren", "yt-dlpを更新") \
X(ABOUT, "About", "Tentang", "О программе", "Über", "このアプリについて") \
X(GAMING_Q, "gaming", "gaming indonesia", "игры прохождение", "Gaming Deutsch", "ゲーム実況") \
X(LIBRARY, "Library", "Koleksi", "Коллекция", "Mediathek", "ライブラリ") \
X(CONTINUE_W, "Continue watching", "Lanjut Tonton", "Продолжить", "Weiterschauen", "続きを見る") \
X(FIND, "Search", "Cari", "Найти", "Suchen", "検索") \
X(NEW, "New", "Baru", "Новое", "Neu", "更新") \
X(RELOAD, "Reload", "Muat ulang", "Обновить", "Neu laden", "更新") \
X(PAUSE, "Pause", "Pause", "Пауза", "Pause", "停止") \
X(YES, "Yes", "Ya", "Да", "Ja", "はい") \
X(CANCEL, "Cancel", "Batal", "Отмена", "Abbrechen", "中止") \
X(SELECT_, "Select", "Pilih", "Выбрать", "Wählen", "決定") \
X(JUMP, "jump", "lompat", "листать", "springen", "ページ") \
X(TYPE_TITLE, "Type a title...", "Ketik judul...", "Введите название...", "Titel eingeben...", "タイトルを入力...") \
X(RECENT, "Recent searches", "Pencarian terakhir", "Недавние запросы", "Letzte Suchen", "最近の検索") \
X(NO_RECENT, "No search history yet", "Belum ada riwayat pencarian", "История поиска пуста", "Noch kein Suchverlauf", "検索履歴はありません") \
X(WHAT, "What do you want to watch?", "Mau nonton apa?", "Что посмотрим?", "Was willst du sehen?", "何を見ますか？") \
X(HOME_EMPTY, "Home is empty", "Beranda kosong", "Главная пуста", "Startseite ist leer", "ホームは空です") \
X(CHECK_NET, "Check server and internet.", "Cek server dan internet.", "Проверьте сервер и сеть.", "Server und Internet prüfen.", "サーバーと回線を確認") \
X(RETRY, "Retry", "Coba lagi", "Повторить", "Erneut", "再試行") \
X(NEW_TIPS, "Finding new videos...", "Mencari saran baru...", "Ищем новые видео...", "Neue Videos werden gesucht...", "おすすめを更新中...") \
X(LOADING_N, "Loading... %d s", "Memuat... %d detik", "Загрузка... %d с", "Lädt... %d s", "読み込み中... %d秒") \
X(SAVE_FAIL, "Could not save", "Gagal menyimpan", "Не удалось сохранить", "Speichern fehlgeschlagen", "保存できませんでした") \
X(RESUME_HEAD, "Continue watching", "Lanjutkan tontonan", "Продолжить просмотр", "Weiterschauen", "続きを見る") \
X(RESUME_Q, "Resume from %d:%02d?", "Lanjutkan dari %d:%02d?", "Продолжить с %d:%02d?", "Ab %d:%02d fortsetzen?", "%d:%02d から再生？") \
X(SURE, "Are you sure?", "Yakin?", "Вы уверены?", "Sicher?", "よろしいですか？") \
X(Q_COOKIE, "Remove cookies from YouPocket?", "Hapus cookies dari YouPocket?", "Удалить cookies из YouPocket?", "Cookies aus YouPocket löschen?", "Cookieを削除しますか？") \
X(Q_HISTORY, "Clear all history?", "Hapus semua riwayat?", "Очистить всю историю?", "Gesamten Verlauf löschen?", "履歴をすべて消去しますか？") \
X(Q_UPDATE, "Update yt-dlp now?", "Update yt-dlp sekarang?", "Обновить yt-dlp сейчас?", "yt-dlp jetzt aktualisieren?", "yt-dlpを更新しますか？") \
X(BURNER, "Use a spare account, not your main one.", "Pakai akun tumbal, bukan akun utama.", "Используйте запасной аккаунт.", "Nutze ein Zweitkonto.", "サブアカウントを使ってください") \
X(VERSION, "version", "versi", "версия", "Version", "バージョン") \
X(NET_WAIT, "Connecting to network...", "Menyambungkan jaringan...", "Подключение к сети...", "Netzwerkverbindung...", "ネットワーク接続中...") \
X(STARTING, "Starting...", "Memulai...", "Запуск...", "Startet...", "起動中...") \
X(READY, "Ready!", "Siap!", "Готово!", "Bereit!", "準備完了！") \
X(NET_FAIL, "Network failed. Enable WLAN in PPSSPP.", "Jaringan gagal. Aktifkan WLAN di PPSSPP.", "Нет сети. Включите WLAN в PPSSPP.", "Kein Netz. WLAN in PPSSPP aktivieren.", "PPSSPPでWLANを有効にしてください") \
X(EMPTY, "Empty list or no results", "Daftar kosong atau tidak ada hasil", "Пусто или ничего не найдено", "Leer oder keine Ergebnisse", "結果がありません") \
X(R_HIST, "History cleared", "Riwayat sudah dihapus", "История очищена", "Verlauf gelöscht", "履歴を消去しました") \
X(R_REFRESH, "Suggestions updated", "Saran diperbarui", "Рекомендации обновлены", "Vorschläge aktualisiert", "おすすめを更新しました") \
X(R_REFRESH_FAIL, "Could not update suggestions", "Gagal memperbarui saran", "Не удалось обновить", "Aktualisierung fehlgeschlagen", "更新できませんでした") \
X(R_UPD_SLOW, "Update too slow. Use Termux.", "Update terlalu lama. Coba lewat Termux.", "Слишком долго. Используйте Termux.", "Zu langsam. Nutze Termux.", "時間切れ。Termuxで更新してください") \
X(R_UPD_FAIL, "Update failed. Check internet.", "Update gagal. Cek internet.", "Ошибка обновления. Проверьте сеть.", "Update fehlgeschlagen.", "更新失敗。回線を確認") \
X(R_UPD_SAME, "yt-dlp is up to date", "yt-dlp sudah terbaru", "yt-dlp уже новый", "yt-dlp ist aktuell", "yt-dlpは最新です") \
X(R_UPD_DONE, "Updated. Restart youpocket.", "Terupdate. Restart youpocket.", "Обновлено. Перезапустите youpocket.", "Aktualisiert. youpocket neu starten.", "更新完了。youpocketを再起動") \
X(R_CK_NONE, "No cookies yet", "Belum ada cookies", "Cookies нет", "Noch keine Cookies", "Cookieはありません") \
X(R_CK_OK, "Cookies installed (not tested)", "Cookies terpasang (belum dites)", "Cookies установлены (не проверены)", "Cookies installiert (ungetestet)", "Cookie設定済み（未テスト）") \
X(R_CK_OLD, "Cookies expired or not logged in", "Cookies kedaluwarsa / bukan login", "Cookies устарели или нет входа", "Cookies abgelaufen/ohne Login", "Cookieが期限切れか未ログイン") \
X(R_CK_BAD, "cookies.txt has no YouTube login", "cookies.txt tidak berisi login", "В cookies.txt нет входа", "cookies.txt ohne YouTube-Login", "cookies.txtにログインがありません") \
X(R_CK_IMPORTED, "Done. Delete cookies.txt in Download.", "Berhasil. Hapus cookies.txt di Download.", "Готово. Удалите cookies.txt из Download.", "Fertig. cookies.txt in Download löschen.", "完了。Downloadのcookies.txtを削除") \
X(R_CK_MISSING, "cookies.txt not in Download folder", "cookies.txt tidak ada di Download", "Нет cookies.txt в Download", "cookies.txt fehlt in Download", "Downloadにcookies.txtがありません") \
X(R_CK_DELETED, "Cookies deleted", "Cookies sudah dihapus", "Cookies удалены", "Cookies gelöscht", "Cookieを削除しました") \
X(DOWNLOAD, "Download", "Unduh", "Скачать", "Laden", "保存") \
X(DL_START, "Downloading. Keep the server running.", "Mengunduh. Biarkan server tetap berjalan.", "Загрузка. Не выключайте сервер.", "Lädt herunter. Server laufen lassen.", "ダウンロード中。サーバーは起動したまま") \
X(DL_REMOVED, "Download deleted", "Unduhan dihapus", "Загрузка удалена", "Download gelöscht", "ダウンロードを削除しました") \
X(DL_BUSY, "Still downloading", "Masih diunduh", "Ещё загружается", "Lädt noch herunter", "まだダウンロード中です") \
X(FAILED, "Failed", "Gagal", "Ошибка", "Fehlgeschlagen", "失敗しました") \
X(OFFLINE, "Offline", "Offline", "Офлайн", "Offline", "オフライン") \
X(CHANNEL, "Channel", "Channel", "Канал", "Kanal", "チャンネル") \
X(QUEUE, "Queue", "Antrean", "Очередь", "Playlist", "キュー") \
X(Q_ADD, "Added to queue", "Masuk antrean", "Добавлено в очередь", "Zur Playlist hinzugefügt", "キューに追加しました") \
X(Q_DEL, "Removed from queue", "Dihapus dari antrean", "Удалено из очереди", "Aus Playlist entfernt", "キューから削除しました") \
X(HOLD_X, "Hold X: Queue", "Tahan X: Antrean", "Держать X: очередь", "X halten: Playlist", "X長押し:キュー") \
X(SUB_LANG, "Subtitle language", "Bahasa subtitle", "Язык субтитров", "Untertitelsprache", "字幕の言語") \
X(NO_SUB, "No subtitles for this video", "Video ini tidak punya subtitle", "У этого видео нет субтитров", "Keine Untertitel verfügbar", "この動画には字幕がありません") \
X(SUB_SIZE, "Subtitle size", "Ukuran subtitle", "Размер субтитров", "Untertitelgröße", "字幕の大きさ") \
X(SIZE_SMALL, "Small", "Kecil", "Мелкий", "Klein", "小") \
X(SIZE_MEDIUM, "Medium", "Sedang", "Средний", "Mittel", "中") \
X(SIZE_LARGE, "Large", "Besar", "Крупный", "Groß", "大") \
X(E_BOT, "YouTube asks for login. Add cookies.", "YouTube minta login. Pasang cookies.", "YouTube просит вход. Добавьте cookies.", "YouTube will Login. Cookies hinzufügen.", "ログインが必要です。Cookieを追加") \
X(E_YTDLP, "yt-dlp problem. Update and restart.", "yt-dlp bermasalah. Update lalu restart.", "Сбой yt-dlp. Обновите и перезапустите.", "yt-dlp-Fehler. Aktualisieren, neu starten.", "yt-dlpを更新して再起動") \
X(E_NET, "Connection failed. Check your network.", "Koneksi gagal. Periksa jaringan Anda.", "Ошибка сети. Проверьте подключение.", "Keine Verbindung. Netzwerk prüfen.", "インターネット接続がありません") \
X(E_GONE, "Video unavailable", "Video tidak tersedia", "Видео недоступно", "Video nicht verfügbar", "再生できませんでした") \
X(R_CK_BROKEN, "Broken cookies. Import again.", "Cookies rusak, impor ulang.", "Cookies повреждены. Импортируйте снова.", "Cookies defekt. Neu importieren.", "Cookieが壊れています") \
X(OPTIONS, "Options", "Opsi", "Параметры", "Optionen", "オプション") \
X(CHAPTERS, "Chapters", "Chapter", "Главы", "Kapitel", "チャプター") \
X(SPEED, "Speed", "Kecepatan", "Скорость", "Tempo", "再生速度") \
X(MUSIC_MODE, "Music mode", "Mode musik", "Только звук", "Musikmodus", "音楽モード") \
X(RELATED, "Related videos", "Video terkait", "Похожие видео", "Ähnliche Videos", "関連動画") \
X(FOLLOW, "Follow channel", "Ikuti channel", "Подписаться", "Kanal folgen", "チャンネルをフォロー") \
X(FOLLOWED, "Channel followed", "Channel diikuti", "Вы подписались", "Kanal gefolgt", "フォローしました") \
X(ALREADY, "Already followed", "Sudah diikuti", "Уже в подписках", "Schon gefolgt", "フォロー中") \
X(MORE, "More", "Lainnya", "Ещё", "Mehr", "その他") \
X(SUBS_NEW, "New from channels", "Video langganan", "Новое из подписок", "Neues aus Abos", "新着動画") \
X(SUBS_MANAGE, "Followed channels", "Kelola langganan", "Мои подписки", "Meine Abos", "フォロー中一覧") \
X(NEWEST, "Latest videos", "Video terbaru", "Новые видео", "Neue Videos", "最新動画") \
X(UNFOLLOW, "Unfollow", "Berhenti ikuti", "Отписаться", "Entfolgen", "解除") \
X(Q_UNFOLLOW, "Unfollow this channel?", "Berhenti mengikuti channel ini?", "Отписаться?", "Nicht mehr folgen?", "フォローを解除しますか") \
X(PLAYLIST_FIND, "Search playlist", "Cari playlist", "Поиск плейлиста", "Playlist suchen", "再生リストを検索") \
X(STATS, "Statistics", "Statistik", "Статистика", "Statistik", "統計") \
X(DOWNLOADS, "Downloads", "Unduhan", "Загрузки", "Downloads", "ダウンロード") \
X(NOTHING, "Nothing here", "Tidak ada isi", "Здесь пусто", "Nichts vorhanden", "項目がありません") \
X(PLEASE_WAIT, "Please wait...", "Mohon tunggu...", "Подождите...", "Bitte warten...", "お待ちください...") \
X(VOLUME, "Volume", "Volume", "Громкость", "Lautstärke", "音量") \
X(TYPE_CMD, "Type youpocket in Termux.", "Ketik youpocket di Termux.", "Введите youpocket в Termux.", "youpocket in Termux eingeben.", "Termuxでyoupocketと入力") \
X(AUTO_CONN, "Connecting automatically...", "Menyambung otomatis...", "Подключение...", "Verbinde automatisch...", "自動で接続中...") \
X(R_NO_REPLY, "No reply from server", "Tidak ada balasan dari server", "Сервер не отвечает", "Keine Antwort vom Server", "サーバーから応答なし") \
X(FOLLOWING, "Following", "Diikuti", "Подписки", "Abos", "フォロー中") \
X(FOLLOW_SHORT, "Follow", "Ikuti", "Подписка", "Folgen", "フォロー") \
X(LAST_UP, "Last upload", "Upload terakhir", "Последнее видео", "Letztes Video", "最終投稿") \
X(NO_FOLLOW, "Triangle on a video, then Follow.", "Belum ada. Segitiga pada video, Ikuti.", "Треугольник на видео: подписка.", "Dreieck auf Video, dann folgen.", "動画で△を押してフォロー") \
X(VAULT, "Saved", "Pustaka", "Сохранённое", "Gespeichert", "保存済み") \
X(DL_VIDEOS, "Downloaded videos", "Video terunduh", "Скачанные видео", "Heruntergeladene Videos", "ダウンロードした動画") \
X(SAVED_PL, "Saved playlists", "Playlist tersimpan", "Сохранённые плейлисты", "Gespeicherte Playlists", "保存した再生リスト") \
X(NO_SAVED_PL, "No saved playlists yet", "Belum ada playlist tersimpan", "Нет сохранённых плейлистов", "Noch keine Playlists", "保存した再生リストはありません") \
X(OPEN, "Open", "Buka", "Открыть", "Öffnen", "開く") \
X(SAVE_PL, "Save / unsave", "Simpan / lepas", "Сохранить", "Merken", "保存") \
X(PL_SAVED, "Playlist saved", "Playlist disimpan", "Плейлист сохранён", "Playlist gespeichert", "再生リストを保存しました") \
X(PL_REMOVED, "Playlist removed", "Playlist dilepas", "Плейлист удалён", "Playlist entfernt", "再生リストを外しました") \
X(BG_MUSIC, "Background music", "Musik latar", "Фоновая музыка", "Hintergrundmusik", "BGM") \
X(D_CHAPTERS, "Jump to a part of this video.", "Lompat ke bagian tertentu di video ini.", "Перейти к части видео.", "Zu einem Abschnitt springen.", "動画の好きな場面へ移動") \
X(D_SPEED, "Change how fast the video plays.", "Ubah kecepatan putar video.", "Изменить скорость видео.", "Wiedergabetempo ändern.", "再生速度を変える") \
X(D_MUSIC, "Audio only with a still picture. Saves data.", "Hanya suara dengan gambar diam. Hemat kuota.", "Только звук. Экономит трафик.", "Nur Ton, Standbild. Spart Daten.", "音声のみ。通信量を節約") \
X(D_SPONSOR, "Skip sponsor, intro and outro parts.", "Lewati bagian sponsor, intro, dan outro.", "Пропуск рекламы и заставок.", "Sponsor, Intro, Outro überspringen.", "宣伝やOPを飛ばす") \
X(D_RELATED, "Show videos similar to this one.", "Tampilkan video yang mirip dengan ini.", "Показать похожие видео.", "Ähnliche Videos anzeigen.", "似た動画を表示") \
X(D_FOLLOW, "Follow this channel. See it in Library > Following.", "Ikuti channel ini. Lihat di Koleksi > Diikuti.", "Подписаться на этот канал.", "Diesem Kanal folgen.", "このチャンネルをフォロー") \
X(NONE, "None", "Tidak ada", "Нет", "Keine", "なし") \
X(G_PLAY, "Playback", "Pemutaran", "Воспроизведение", "Wiedergabe", "再生") \
X(G_LOOK, "Display and sound", "Tampilan dan suara", "Вид и звук", "Anzeige und Ton", "表示とサウンド") \
X(G_DATA, "Account and data", "Akun dan data", "Аккаунт и данные", "Konto und Daten", "アカウントとデータ") \
X(G_OTHER, "Other", "Lainnya", "Другое", "Sonstiges", "その他") \
X(PREM_M, "This video premieres in %d minutes", "Video ini akan tayang dalam %d menit lagi", "Это видео выйдет через %d мин.", "Dieses Video erscheint in %d Min.", "この動画は%d分後に公開されます") \
X(PREM_H, "This video premieres in %d hours", "Video ini akan tayang dalam %d jam lagi", "Это видео выйдет через %d ч.", "Dieses Video erscheint in %d Std.", "この動画は%d時間後に公開されます") \
X(PREM_D, "This video premieres in %d days", "Video ini akan tayang dalam %d hari lagi", "Это видео выйдет через %d дн.", "Dieses Video erscheint in %d Tagen", "この動画は%d日後に公開されます") \
X(PREM_X, "This video has not premiered yet", "Video ini belum tayang", "Это видео ещё не вышло", "Dieses Video ist noch nicht da", "この動画はまだ公開されていません")

#define X_ID(id, en, in, ru, de, ja) T_##id,
enum { TEXTS(X_ID) T_COUNT };
#undef X_ID

#define X_ROW(id, en, in, ru, de, ja) { en, in, ru, de, ja },
static const char *const TR[T_COUNT][LANG_COUNT] = { TEXTS(X_ROW) };
#undef X_ROW

static const char *const LANG_NAME[LANG_COUNT] =
    { "English", "Bahasa Indonesia", "Русский", "Deutsch", "日本語" };

static int lang = LANG_EN;
#define _(id) (TR[T_##id][lang])

#endif
