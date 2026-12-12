// Translations from jellyfin-web/src/strings/, only the strings this page uses.
// Languages with none of them are left out; missing strings fall back to en-us.
// Generated with:
// jq -n '[inputs | { lang: input_filename | split(".")[0], LabelServerHost, LabelServerHostHelp, Connect, MessageUnableToConnectToServer } | with_entries(select(.value != null)) | select(length > 1)]' *.json

const languages = [
  {"lang":"af","Connect":"Konnekteer"},
  {"lang":"ar","LabelServerHost":"المضيف","LabelServerHostHelp":"192.168.1.100:8096 أو https://myserver.com","Connect":"إتصال","MessageUnableToConnectToServer":"لم نستطع الاتصال إلى الخادم المختار في الوقت الحالي. الرجاء التأكد من أنه يعمل ثم المحاولة مرة أخرى."},
  {"lang":"be-by","LabelServerHost":"Вядучы","LabelServerHostHelp":"192.168.1.100:8096 або https://myserver.com","Connect":"Падлучыцца","MessageUnableToConnectToServer":"Мы не можам зараз падключыцца да выбранага сервера. Упэўніцеся, што ён запушчаны, і паўтарыце спробу."},
  {"lang":"bg-bg","LabelServerHost":"Хост","LabelServerHostHelp":"192.168.1.100:8096 или https://myserver.com","Connect":"Свързване","MessageUnableToConnectToServer":"В момента не можем да се свържем с избрания сървър. Моля, уверете се, че работи и опитайте отново."},
  {"lang":"bn_BD","Connect":"কানেক্ট"},
  {"lang":"ca","LabelServerHost":"Amfitrió","LabelServerHostHelp":"192.168.1.100:8096 o https://myserver.com","Connect":"Connecta","MessageUnableToConnectToServer":"No es pot connectar amb el servidor seleccionat en aquest moment. Assegureu-vos que està funcionant i torni a intentar-ho."},
  {"lang":"cs","LabelServerHost":"Host","LabelServerHostHelp":"192.168.1.100:8096 nebo https://mujserver.cz","Connect":"Připojit","MessageUnableToConnectToServer":"Nejsme schopni se připojit k vybranému serveru právě teď. Prosím, ujistěte se, že je spuštěn a zkuste to znovu."},
  {"lang":"cy","LabelServerHost":"Lletywr","Connect":"Cysylltu"},
  {"lang":"da","LabelServerHost":"Vært","LabelServerHostHelp":"F. eks: 192.168.1.100:8096 eller https://myserver.com","Connect":"Forbind","MessageUnableToConnectToServer":"Vi kan ikke forbinde til den valgte server på nuværende tidspunkt. Sikrer dig venligst at serveren kører og prøv igen."},
  {"lang":"de","LabelServerHost":"Adresse","LabelServerHostHelp":"192.168.1.100:8096 oder https://myserver.com","Connect":"Verbinden","MessageUnableToConnectToServer":"Wir können gerade keine Verbindung zum gewählten Server herstellen. Bitte stelle sicher, dass dieser läuft und versuche es erneut."},
  {"lang":"el","LabelServerHost":"Host","LabelServerHostHelp":"192.168.1.100:8096 ή https://myserver.com","Connect":"Σύνδεση","MessageUnableToConnectToServer":"Δεν είναι δυνατή η σύνδεση με τον επιλεγμένο διακομιστή αυτή τη στιγμή. Βεβαιωθείτε ότι εκτελείται και προσπαθήστε ξανά."},
  {"lang":"en-gb","LabelServerHost":"Server Address","LabelServerHostHelp":"192.168.1.100:8096 or https://myserver.com","Connect":"Connect","MessageUnableToConnectToServer":"We're unable to connect to the selected server right now. Please ensure it is running and try again."},
  {"lang":"en-us","LabelServerHost":"Server Address","LabelServerHostHelp":"192.168.1.100:8096 or https://myserver.com","Connect":"Connect","MessageUnableToConnectToServer":"We're unable to connect to the selected server right now. Please ensure it is running and try again."},
  {"lang":"eo","LabelServerHost":"Gastigo","LabelServerHostHelp":"192.168.1.100:8096 aŭ https://myserver.com","Connect":"Konektu","MessageUnableToConnectToServer":"Ni ne povas konektiĝi al la elektita servilo nun. Certigi, ke ĝi funkcias kaj provi denove."},
  {"lang":"es-ar","LabelServerHost":"Host","LabelServerHostHelp":"192.168.1.100:8096 o https://miservidor.com","Connect":"Conectar","MessageUnableToConnectToServer":"No podemos conectarnos al servidor seleccionado en este momento. Asegúrese de que se esté ejecutando e intente nuevamente."},
  {"lang":"es-mx","LabelServerHost":"Servidor","LabelServerHostHelp":"192.168.1.100:8096 o https://miservidor.com","Connect":"Conectar","MessageUnableToConnectToServer":"No podemos conectarnos al servidor seleccionado en este momento. Por favor, asegúrate de que está funcionando e inténtalo de nuevo."},
  {"lang":"es","LabelServerHost":"Host","LabelServerHostHelp":"192.168.1.100:8096 o https://miservidor.com","Connect":"Conectar","MessageUnableToConnectToServer":"No podemos conectar con el servidor seleccionado ahora mismo. Por favor, asegúrate de que esta funcionando e inténtalo otra vez."},
  {"lang":"es_419","LabelServerHost":"Servidor","LabelServerHostHelp":"192.168.1.100:8096 o https://miservidor.com","Connect":"Conectar","MessageUnableToConnectToServer":"No podemos conectarnos al servidor seleccionado en este momento. Por favor, asegúrate de que está funcionando e inténtalo de nuevo."},
  {"lang":"et","LabelServerHost":"Peremeesmasin","LabelServerHostHelp":"192.168.1.100:8096 või https://myserver.com","Connect":"Ühenda","MessageUnableToConnectToServer":"Me ei saa praegu valitud serveriga ühendust. Veendu, et see töötab ja proovi uuesti."},
  {"lang":"eu","LabelServerHost":"Host","LabelServerHostHelp":"192.168.1.100: 8096 edo https://miservidor.com","Connect":"Konektatu","MessageUnableToConnectToServer":"Ezin dugu une honetan hautatutako zerbitzariarekin konektatu. Mesedez, ziurtatu funtzionatzen ari dela eta saiatu berriro."},
  {"lang":"fa","LabelServerHost":"میزبان","LabelServerHostHelp":"192.168.1.100:8096 یا https://myserver.com","Connect":"اتصال"},
  {"lang":"fi","LabelServerHost":"Isäntä","LabelServerHostHelp":"192.168.1.100:8096 tai https://myserver.com","Connect":"Yhdistä","MessageUnableToConnectToServer":"Valittuun palvelimeen yhdistäminen epäonnistui. Tarkista, että se on päällä ja yritä uudestaan."},
  {"lang":"fil","LabelServerHost":"Host","LabelServerHostHelp":"192.168.1.100:8096 o https://myserver.com","Connect":"Kumonekta","MessageUnableToConnectToServer":"Hindi kami makakonekta sa napiling server sa ngayon. Pakitiyak na ito ay tumatakbo at subukang muli."},
  {"lang":"fr-ca","LabelServerHost":"Hôte","LabelServerHostHelp":"192.168.1.100:8096 ou https://monserveur.com","Connect":"Connexion","MessageUnableToConnectToServer":"Impossible de se connecter au serveur sélectionné. Assurez-vous qu'il est opérationnel."},
  {"lang":"fr","LabelServerHost":"Nom d'hôte","LabelServerHostHelp":"192.168.1.1:8096 ou https://monserveur.com","Connect":"Se connecter","MessageUnableToConnectToServer":"Nous sommes dans l'impossibilité de nous connecter au serveur sélectionné. Veuillez vérifier qu'il est opérationnel et réessayez."},
  {"lang":"gl","Connect":"Conectar"},
  {"lang":"he","LabelServerHost":"מארח","LabelServerHostHelp":"192.168.1.100:8096 או https://myserver.com","Connect":"התחבר"},
  {"lang":"hr","LabelServerHost":"Domaćin","LabelServerHostHelp":"192.168.1.100:8096 ili https://myserver.com","Connect":"Povezati","MessageUnableToConnectToServer":"Nismo u mogućnosti spojiti se na odabrani poslužitelj. Provjerite dali je pokrenut i pokušajte ponovno."},
  {"lang":"hu","LabelServerHost":"Kiszolgáló","LabelServerHostHelp":"192.168.1.100:8096 vagy https://myserver.com","Connect":"Kapcsolódás","MessageUnableToConnectToServer":"Jelenleg nem tudunk csatlakozni a kiválasztott szerverhez. Győződj meg róla, hogy fut és próbáld meg újra."},
  {"lang":"hy","LabelServerHostHelp":"192.168.1.100:8096 կամ https://myserver.com"},
  {"lang":"id","LabelServerHost":"Host","LabelServerHostHelp":"192.168.1.100:8096 atau https://myserver.com","Connect":"Sambung","MessageUnableToConnectToServer":"Kami tidak dapat terhubung ke server yang dipilih sekarang. Harap pastikan itu berjalan dan coba lagi."},
  {"lang":"is-is","Connect":"Tengjast"},
  {"lang":"it","LabelServerHost":"Host","LabelServerHostHelp":"192.168.1.100:8096 o https://myserver.com","Connect":"Connetti","MessageUnableToConnectToServer":"Non siamo in grado di connettersi al server selezionato al momento. Per favore assicurati che sia in esecuzione e riprova."},
  {"lang":"ja","LabelServerHost":"ホスト","LabelServerHostHelp":"192.168.1.100:8096 又は https://myserver.com","Connect":"接続","MessageUnableToConnectToServer":"現在、選択されたサーバーへの接続ができません。稼働していることを確認しもう一度やり直してください。"},
  {"lang":"kk","LabelServerHost":"Tüiın","LabelServerHostHelp":"192.168.1.100:8096 nemese https://myserver.com","Connect":"Qosylu","MessageUnableToConnectToServer":"Tañdalğan serverge qosyluymyz däl qazır mümkın emes. Būl ıske qosylğanyna köz jetkızıñız jäne ärekettı keiın qaitalañyz."},
  {"lang":"ko","LabelServerHost":"호스트","LabelServerHostHelp":"192.168.1.100:8096 또는 https://myserver.com","Connect":"접속","MessageUnableToConnectToServer":"선택한 서버에 연결할 수 없습니다. 서버가 실행 중인지 확인후 다시 시도하세요."},
  {"lang":"lt-lt","LabelServerHostHelp":"192.168.1.100:8096 arba https://manoserveris.lt","Connect":"Prisijungti"},
  {"lang":"lv","LabelServerHost":"Resursdators","LabelServerHostHelp":"192.168.1.100:8096 vai https://myserver.com","Connect":"Savienot","MessageUnableToConnectToServer":"Mēs pašlaik nevaram sazināties ar izvēlēto serveri. Pārliecinies ka tas strādā, un mēģini vēlreiz."},
  {"lang":"mk","Connect":"Поврзи"},
  {"lang":"ml","LabelServerHost":"ഹോസ്റ്റ്","LabelServerHostHelp":"192.168.1.100:8096 അല്ലെങ്കിൽ https://myserver.com","Connect":"ബന്ധിപ്പിക്കുക","MessageUnableToConnectToServer":"തിരഞ്ഞെടുത്ത സെർവറിലേക്ക് ഞങ്ങൾക്ക് ഇപ്പോൾ കണക്റ്റുചെയ്യാൻ കഴിയില്ല. ഇത് പ്രവർത്തിക്കുന്നുവെന്ന് ഉറപ്പാക്കി വീണ്ടും ശ്രമിക്കുക."},
  {"lang":"ms","Connect":"Sambung"},
  {"lang":"my","Connect":"ချိတ်ဆက်ပါ"},
  {"lang":"nb","LabelServerHost":"Vertsnavn","LabelServerHostHelp":"192.168.1.100:8096 eller https://minserver.no","Connect":"Koble til","MessageUnableToConnectToServer":"Vi klarte ikke å koble til den valgte serveren akkurat nå. Vennligst sørg for at den kjører og prøv på nytt."},
  {"lang":"nl","LabelServerHost":"Host","LabelServerHostHelp":"192.168.1.100:8096 of https://mijnserver.nl","Connect":"Verbinden","MessageUnableToConnectToServer":"Het is momenteel niet mogelijk met de geselecteerde server te verbinden. Controleer of deze draait en probeer het opnieuw."},
  {"lang":"nn","Connect":"Kople til"},
  {"lang":"pa","Connect":"ਕਨੈਕਟ ਕਰੋ"},
  {"lang":"pl","LabelServerHost":"Serwer","LabelServerHostHelp":"192.168.1.100:8096 lub https://mojserwer.pl","Connect":"Połącz","MessageUnableToConnectToServer":"Połączenie z wybranym serwerem jest teraz niemożliwe. Upewnij się, że jest uruchomiony i spróbuj ponownie."},
  {"lang":"pt-br","LabelServerHost":"Servidor","LabelServerHostHelp":"192.168.1.100:8096 ou https://meuservidor.com","Connect":"Conectar","MessageUnableToConnectToServer":"Não foi possível conectar ao servidor selecionado. Por favor, verifique se está sendo executado e tente novamente."},
  {"lang":"pt-pt","LabelServerHost":"Servidor","LabelServerHostHelp":"192.168.1.100:8096 ou https://omeudominio.com","Connect":"Ligar","MessageUnableToConnectToServer":"Não foi possível estabelecer ligação ao servidor. Por favor, certifique-se de que o servidor está a correr e tente de novo."},
  {"lang":"pt","LabelServerHost":"Servidor","LabelServerHostHelp":"192.168.1.100:8096 ou https://omeudominio.com","Connect":"Ligar","MessageUnableToConnectToServer":"Não foi possível estabelecer ligação ao servidor. Por favor, certifique-se que o servidor está a correr e tente de novo."},
  {"lang":"ro","LabelServerHost":"Gazdă","LabelServerHostHelp":"192.168.1.100:8096 sau https://myserver.com","Connect":"Conectare","MessageUnableToConnectToServer":"Nu putem să ne conectăm la serverul selectat în acest moment. Vă rugăm să vă asigurați că funcționează și încercați din nou."},
  {"lang":"ru","LabelServerHost":"Узел","LabelServerHostHelp":"192.168.1.100:8096 или https://myserver.com","Connect":"Соединиться","MessageUnableToConnectToServer":"Мы не можем подсоединиться к выбранному серверу в данный момент. Убедитесь, что он запущен и повторите попытку."},
  {"lang":"sk","LabelServerHost":"Hosť","LabelServerHostHelp":"192.168.1.100:8096 alebo https://mojserver.sk","Connect":"Pripojiť","MessageUnableToConnectToServer":"Nie sme schopný sa aktuálne pripojiť k vybranému serveru. Prosím, uistite sa, že je spustený a skúste to znovu."},
  {"lang":"sl-si","LabelServerHost":"Naslov strežnika","LabelServerHostHelp":"192.168.1.100:8096 ali https://myserver.com","Connect":"Poveži","MessageUnableToConnectToServer":"Povezava s strežnikom trenutno ni mogoča. Preverite, da je strežnik zagnan in poskusite ponovno."},
  {"lang":"sq","Connect":"Lidhu"},
  {"lang":"sr","LabelServerHost":"Домаћин","LabelServerHostHelp":"192.168.1.100:8096 или https://myserver.com","Connect":"Повежи","MessageUnableToConnectToServer":"Тренутно нисмо у могућности да се повежемо са изабраним сервером. Уверите се да је покренут и покушајте поново."},
  {"lang":"sv","LabelServerHost":"Värd","LabelServerHostHelp":"192.168.1.100:8096 eller https://min.server.com","Connect":"Anslut","MessageUnableToConnectToServer":"Vi kunde inte upprätta en anslutning till vald server just nu. Försäkra dig om att den är påslagen och försök igen."},
  {"lang":"ta","LabelServerHost":"தொகுப்பாளர்","LabelServerHostHelp":"192.168.1.100:8096 or https://myserver.com","Connect":"இணைக்கவும்","MessageUnableToConnectToServer":"தேர்ந்தெடுக்கப்பட்ட சேவையகத்துடன் இப்போது எங்களால் இணைக்க முடியவில்லை. இது இயங்குவதை உறுதிசெய்து மீண்டும் முயற்சிக்கவும்."},
  {"lang":"te","LabelServerHost":"హోస్ట్","LabelServerHostHelp":"192.168.1.100:8096 లేదా https://myserver.com","Connect":"కనెక్ట్ చేయండి","MessageUnableToConnectToServer":"మేము ప్రస్తుతం ఎంచుకున్న సర్వర్‌కు కనెక్ట్ చేయలేకపోయాము. దయచేసి ఇది నడుస్తున్నట్లు నిర్ధారించుకోండి మరియు మళ్లీ ప్రయత్నించండి."},
  {"lang":"th","Connect":"เชื่อมต่อ"},
  {"lang":"tr","LabelServerHost":"Ana Bilgisayar","LabelServerHostHelp":"192.168.1.100:8096 veya https://sunucum.com","Connect":"Bağlan","MessageUnableToConnectToServer":"Seçilen sunucuya şu anda bağlanamıyoruz. Lütfen sunucunun çalıştığından emin olun ve tekrar deneyin."},
  {"lang":"uk","LabelServerHost":"Хост","LabelServerHostHelp":"192.168.1.100:8096 або https://myserver.com","Connect":"Підключитись","MessageUnableToConnectToServer":"Наразі неможливо підключитися до обраного сервера. Будь ласка, переконайтеся, що він запущений і спробуйте ще раз."},
  {"lang":"ur_PK","LabelServerHost":"میزبان","LabelServerHostHelp":"192.168.1.100:8096 یا https://myserver.com","Connect":"جڑیں","MessageUnableToConnectToServer":"ہم ابھی منتخب سرور سے رابطہ قائم کرنے سے قاصر ہیں۔ براہ کرم یقینی بنائیں کہ یہ چل رہا ہے اور دوبارہ کوشش کریں۔"},
  {"lang":"uz","Connect":"Ulanish"},
  {"lang":"vi","LabelServerHost":"Máy chủ","LabelServerHostHelp":"192.168.1.100:8096 hoặc https://myserver.com","Connect":"Kết nối","MessageUnableToConnectToServer":"Chúng tôi không thể kết nối với máy chủ đã chọn ngay bây giờ. Hãy đảm bảo rằng nó đang chạy và thử lại."},
  {"lang":"zh-cn","LabelServerHost":"主机","LabelServerHostHelp":"192.168.1.100:8096 或 https://myserver.com","Connect":"连接","MessageUnableToConnectToServer":"现在无法连接所选择的服务器，请确保该服务器目前正在运行。"},
  {"lang":"zh-hk","LabelServerHost":"主機","LabelServerHostHelp":"192.168.1.100:8096 或是 https://myserver.com","Connect":"連接","MessageUnableToConnectToServer":"無法連接到所選的伺服器，請先檢查伺服器的運作情況。"},
  {"lang":"zh-tw","LabelServerHost":"主機","LabelServerHostHelp":"192.168.1.100:8096 或是 https://myserver.com","Connect":"連線","MessageUnableToConnectToServer":"無法連上所選的伺服器，請確保伺服器正在運作中。"},
  {"lang":"zu","Connect":"Xhuma"}
];

const fallbackLanguage = 'en-us';

function getDefaultLanguage() {
  if (navigator.language) {
      return navigator.language;
  }
  if (navigator.userLanguage) {
      return navigator.userLanguage;
  }
  if (navigator.languages && navigator.languages.length) {
      return navigator.languages[0];
  }

  return fallbackLanguage;
}

let language = getDefaultLanguage().toLowerCase();

if (!languages.find(l => l.lang === language)) {
  language = language.split('-')[0];
}

if (!languages.find(l => l.lang === language)) {
  language = fallbackLanguage;
}

const languageStrings = languages.find(l => l.lang === language);
const fallbackStrings = languages.find(l => l.lang === fallbackLanguage);

document.documentElement.lang = languageStrings.lang;

const titleText = languageStrings.LabelServerHost || fallbackStrings.LabelServerHost || 'Server Address';
const connectText = languageStrings.Connect || fallbackStrings.Connect;

document.getElementById('title').innerText = titleText;
document.getElementById('title').setAttribute('data-original-text', titleText);
document.getElementById('address').placeholder = languageStrings.LabelServerHostHelp || fallbackStrings.LabelServerHostHelp;
document.getElementById('connect-button').innerText = connectText;
document.getElementById('connect-button').setAttribute('data-original-text', connectText);
// No translation exists for these two in jellyfin-web.
window.cancelButtonText = 'Cancel';
window.connectingText = 'Connecting to';
window.connectFailedText = languageStrings.MessageUnableToConnectToServer ||
    fallbackStrings.MessageUnableToConnectToServer;
