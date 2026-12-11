# Molnuppkopplad Termostat med AWS

OBS: Det här projektet hänger ihop med gränssnittet i repot [mawall7/exempel2_amplify](https://github.com/mawall7/exempel2_amplify), där temperaturkurvor visas och måltemperatur (SetTemp) styrs i React.

## Översikt och behov
Projektet är en inbyggd IoT-lösning för att styra och övervaka en värmekälla på distans, till exempel i ett värmeskåp, med automatiska larm vid avvikande temperatur.

AWS binder samman två skilda delar: mikrokontrollern (ESP32) och webbappen i AWS Amplify. AWS IoT Core sköter MQTT-trafiken och tillståndshanteringen via Device Shadow, medan en Lambda-funktion fungerar som API-brygga som tar emot REST-anrop och uppdaterar värden i Shadow.

## Komponenter och hårdvara
- Mikrokontroller (MCU): ESP32 Nano
- Relä: SRD-05VDC-SL-C
- Värmekälla: Ugnslampa (Osram G9)
- Strömförsörjning: AC/DC-adapter (12V)
- Testknapp: En fysisk knapp på enheten för att skicka temperaturdata direkt vid manuell testning.

## Funktioner och styrning
- Temperaturreglering: Önskat målvärde (SetTemp) sätts i webbappen (React/Amplify). När temperaturen hamnar 0,5 grader över eller under SetTemp slår mikrokontrollern på eller bryter strömmen till ugnslampan via sina I/O-pinnar.
- Ändring av SetTemp via Amplify: När ett nytt värde sparas i appen körs funktionen updateShadowSetTemp i App.tsx, som skickar en fetch till en AWS Lambda Function URL. Lambda-funktionen (skriven i Python) uppdaterar därefter desired-tillståndet i Device Shadow.

### Firmware skickar telemetridata
<img width="494" height="100" alt="high_temp" src="https://github.com/user-attachments/assets/794182cf-d9a9-4628-b220-50de89fefa3f" />

### Amplify-webbapplikation (temperaturdata och SetPoint)
<img width="602" height="513" alt="temp_kurva" src="https://github.com/user-attachments/assets/e491f07f-9bfd-4ecf-bf9d-4afe9a6ef792" />

Grafen visar hur temperaturen regleras mot det inställda målvärdet på 22 °C (blå streckad linje). De mindre svängningarna beror på termostatens hysteres (±0,5 °C) när relät slår av och på värmekällan, medan kurvan stabiliserar sig runt målvärdet.

## Arkitektur
<img width="1344" height="756" alt="image_1f38f10e" src="https://github.com/user-attachments/assets/6f0ae6ed-26a6-4fed-b644-86854c92f791" />

### Fördelar med arkitekturen
- Oberoende drift: AWS fungerar oberoende av om ESP32:an är uppkopplad för stunden. Om enheten tappar Wi-Fi kan användaren ändå ändra inställningar i Amplify-appen. Så fort ESP32:an kopplar upp sig igen läser den av det nya tillståndet och utför kommandot.
- Hög säkerhet: Webbappen kommunicerar aldrig direkt med ESP32:an. Hårdvaran saknar öppna portar mot internet och appen behöver inte känna till enhetens IP-adress eller certifikat. Trafiken mellan enheten och AWS IoT Core krypteras med TLS och autentiseras med unika enhetscertifikat.
- Skalbarhet: Samtliga använda AWS-tjänster är automatiskt skalbara:
  - AWS IoT Core kan hantera miljarder anslutna enheter och biljoner MQTT-meddelanden utan manuell infrastrukturkonfiguration.
  - DynamoDB är en NoSQL-databas som hanterar miljontals förfrågningar per sekund och sprider ut datan över flera servrar automatiskt.
  - AWS Lambda startar automatiskt nya instanser parallellt vid hög belastning (vid 1 000 samtidiga klick körs 1 000 funktioner parallellt).

## Datalagring i DynamoDB och S3
Projektet kombinerar två olika lagringssätt beroende på om datan används i realtid eller sparas som historik:

### Realtidsdata i DynamoDB
AWS IoT Core tar emot MQTT-meddelanden och triggar en IoT Rule som lagrar temperaturdatan i DynamoDB med device_id som Partition Key och timestamp som Sort Key. Detsamma gäller larmhändelser som skickas när temperaturen avviker från SetTemp under en längre tid än tillåten tidsgräns (timeAllowedUnderTempLimit). DynamoDB används eftersom webbappen kräver snabba läsningar för att rita upp realtidskurvan.

### Långtidsarkivering i Amazon S3
Amazon S3 (Simple Storage Service) är en objektlagringstjänst som är betydligt billigare än en databas för stora mängder historisk sensordata. För att slippa fylla databasen med gammal historik flyttas datan automatiskt till S3 i tre steg:
1. Ta emot och spara (IoT Core och DynamoDB): En IoT-regel tar emot temperaturvärden från enheten och sparar dem i DynamoDB med en tidsstämpel.
2. Flytta var 30:e minut (EventBridge och Lambda): En schemalagd Lambda-funktion vaknar var 30:e minut via EventBridge, hämtar all data som är äldre än 30 minuter och sparar ihop den i en samlad .json-fil i S3.
3. Städa databasen (Lambda och TTL): När filen är sparad i S3 raderar funktionen de gamla raderna från databasen så att den hålls snabb och billig. Som extra säkerhet finns en automatisk tidsgräns (TTL) på 1 timme i databasen som städar bort gammal data ifall flytten någon gång skulle stoppas.

<img width="316" height="353" alt="s3bucketsaved" src="https://github.com/user-attachments/assets/06cb5004-3aac-4fcb-8bf9-9b41f94471f0" />

## Alarm och pushnotis till Discord
När temperaturen har legat konstant över eller under SetTemp under en bestämd tid (timeAllowed) rapporterar ESP32:an alarm: true till sin Device Shadow.

<img width="427" height="39" alt="esp32reportedsuccessalarm" src="https://github.com/user-attachments/assets/f4d3be85-90f2-42c8-a8fb-1e976de70319" />

### Så fungerar larmkedjan
1. En IoT Rule prenumererar på topicen shadow/update/documents.
2. Eftersom dokumentet innehåller både föregående (previous) och aktuellt (current) tillstånd kan SQL-regeln kontrollera när alarm ändras från false till true.
3. Regeln anropar en Lambda-funktion som skickar en pushnotis via en webhook till kanalen #general i Discord.

<img width="789" height="231" alt="tempdiscalarm" src="https://github.com/user-attachments/assets/161301bc-0d05-4ab8-a3c6-34649498f7cc" />


### Arkitekturval för larmhantering
- Nuvarande lösning (Alternativ A - Logik i ESP32): ESP32:an håller koll på tiden lokalt och skickar alarm: true till Shadow reported när avvikelsen (±0,5 °C) varat i X minuter. Fördelen är att inga extra AWS-tjänster behövs, vilket gör lösningen billigast. Nackdelen är att ett initialvärde (alarm: false) måste skickas vid uppstart i firmware så att värdet inte är NULL i Shadow.
- Alternativ lösning (Alternativ B - Logik i AWS): ESP32:an skickar bara rådata (temperatur), medan en IoT Rule jämför mot Shadow och anropar Lambda som sparar en tidsstämpel i DynamoDB. Fördelen är att gränser enkelt kan ändras i molnet utan att röra ESP32:an, men det kräver mer kod och fler sammankopplade tjänster.

## Förbättringar och TODO
- Ändra intervall och av/på i Amplify: I första versionen kan mätintervall och av/på-läge endast ändras direkt via desired i AWS Classic Shadow. Detta kan byggas in i webbgränssnittet framöver.
- Tillfällig avaktivering av larm vid uppstart: Vid kallstart tar uppvärmningen av lådan längre tid, vilket kan utlösa upprepade larm innan måltemperaturen nåtts. En knapp i appen för att tillfälligt pausa larmet vore en bra förbättring (Discord klarar dock att ta emot cirka 30 meddelanden per minut).
- Flytta maxtid för larm till Amplify: Möjlighet att ställa in timeAllowed direkt i webbappen istället för i AWS Shadow.
- Skärpt CORS-policy: Under testning har CORS (Access-Control-Allow-Origin) på Lambda Function URL:en varit inställd på * (allow all). Inför skarp drift bör detta bytas ut mot Amplify-appens egen URL för att förhindra obehöriga anrop.
-till discord kan man också rapportera den aktuella setTemperaturen

