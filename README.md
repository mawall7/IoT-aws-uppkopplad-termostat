OBS Hör ihop med frontend amplify projektet i repos https://github.com/mawall7/exempel2_amplify (för visualisering av data i React och styrning av SetTemp) 

Projektet är ett embedded/IoT projekt och är en IoT reglerad termostat. AWS används för att här koppla ihop två helt skilda system , hårdvara/ firware (ESP32) och en Amplifyapplikation. AWS-IoTCore fungerar då som MQTT broker och tillståndshanterare medan Lambda fungerar som brygga(API) och tar emot REST kommandon och uppdaterar värden via Shadow.  

Komponenter och Mcu:
ESP32 Nano, Relä(SRD-05VDC-SL-C), ugnslampa (Osram G9), AC/DC Adapter (12V)

Firmware skickar telemetridata: 


<img width="494" height="100" alt="high_temp" src="https://github.com/user-attachments/assets/794182cf-d9a9-4628-b220-50de89fefa3f" />




Amplify/WebApplikation (visar skickad temperaturdata och SetPoint):

<img width="602" height="513" alt="temp_kurva" src="https://github.com/user-attachments/assets/e491f07f-9bfd-4ecf-bf9d-4afe9a6ef792" />


Grafen visar hur temperaturen regleras mot det inställda målvärdet på 22 °C (blå streckad linje). De mindre svängningarna beror på termostatens hysteres (±0,5 °C) när relät slår av och på värmekällan, medan kurvan stabiliserar sig runt målvärdet.



Funktioner: 

Temperatur setpoint (SetTemp) kan sättas via en webapplikation (React/Amplify) och termostatens funktionalitet i fimware svarar både då temperaturen är för låg eller för hög, dvs vid en temperatur på 0.5 grader celsius under eller över set point. Då kommer termostaten sätta på eller bryta strömmen för att i sin tur reglera ugnslampans ström via ESP32 I/O pins och temperaturen kan på detta sätt styras via AWS. 

Arkitektur: 

<img width="1344" height="756" alt="image_1f38f10e" src="https://github.com/user-attachments/assets/6f0ae6ed-26a6-4fed-b644-86854c92f791" />





Fördelar med arkitekturen : 

AWS kan användas oberoende av uppkoppling av ESP32. Om ESP32 tappar Wi-Fi uppkoppling kan användaren ändå göra ändringar i Amplify-appen. Så fort ESP32:an kopplar upp sig igen läser den av det nya tillståndet och utför kommandot.

Säkerhet: Appen kommunicerar aldrig direkt med ESP32:an. Hårdvaran behöver inga öppna portar mot internet, och appen behöver inte känna till enhetens IP-adress eller certifikat.

Skalbarhet: De använda tjänsterna i AWS är samtliga skalbara. 
-IoT Core kan hanterar miljarder anslutna enheter och biljoner MQTT-meddelanden om man vill ansluta fler enheter 
utan att behöva konfigurera någon infrastruktur. 
-DynamoDb är en NoSQL-databas som hanterar miljontals förfrågningar per sekund och sprider ut datan över flera servrar automatiskt och ger flexibilitet. 
-AWS Lambda startar automatiskt en ny instans och vid 1 000 samtidiga klick körs 1 000 funktioner parallellt.

knapp:
En knapp för testning så att temperatur kan skickas när man önskar vid testning. 

DynamoDb

OBS IoT Core via mqtmessages triggar DynamoDb att lagra temp data via en Rule som lagrar data med partidion key(device id) och
SortKey(TimeStamp). Detsamma gäller Alarm som också skickas via ESP32 firmware när temperaturen överstiger eller understiger setTemp under en tidsgräns för det (timeAllowedUnderTempLimit).

Kommentarer:

Beskrivning av fördelar med implemetationer av följande.

Vissa förbättringar kan göras: 

Se till så att man även kan skicka och ändra intervall för skickad temp från. I första versionen kan man bara ändra det direkt i aws classic shadow state desired. Även skulle man kunna implementera så att termostaten kan stängas av och sättas på och sätta intervall för mätning av temperatur , vilket i nuvarande version styrs via shadow. Dock kan även tempereratur skickas från
hårdvaron när man önskat via en knapp för testning istället för att tempertur skickas enligt interval(Classic Shadow).


-Alarm och Pushnotis till discord
 Vid alarm när temperaturen varit konstant över/under setTemp under en tid (timeAllowed). ESP32 rapporterar då alarm true till
 till Shadow. 

 <img width="427" height="39" alt="esp32reportedsuccessalarm" src="https://github.com/user-attachments/assets/f4d3be85-90f2-42c8-a8fb-1e976de70319" />

  
 Notisen skickas genom en lambda function som triggas genom en Action via en SQL/ IoT Rule. Regeln prenumererar på  topicen shadow/update/documents och regeln kontrollerar i sin tur om Alarm ändrat state från false till true och lambda funktionen triggas då och notis skickas då till en discordserver url på kanalen #general :
 (https://discord.com/api/webhooks/...
   
<img width="670" height="272" alt="alarmsdiscord" src="https://github.com/user-attachments/assets/6a6ae820-4571-426f-82ad-8bc5d714199c" />


TODO: obs nu skickas larmet såfort tidsgränsen uppnåtts och temperaturen under den tiden varit för hög eller låg
vilket innebär att vid uppstart då uppvärmning av boxen tar längre tid kommer flera alarm att skickas. En knapp skulle
kunna läggas till som kan avaktivera alarmet tillfälligt. Dock klarar ändå Discord att ta emot ca 30 meddelanden / minut.   

(Valt alernativ är för närvarade A, men, en förbättring(ToDo) är B att även flytta inställning av maxtiden för (temp över setpoint) innan alarm triggas till Amlify istället för att behöva sätta det i AWS Shadow.

Alternativ	
A. ESP32 håller koll på tiden lokalt. När avvikelsen (±0,5 °C) varat i X minuter skickar den alarm: true till Shadow.
skickar då alarm true till shadow reported.
IoT Rule triggar Lambda direkt.	Genom att prenumerera på shadow/update/documents får IoT Regeln tilgång till både nuvarande (previous)
och nuvarande (current) tillstånd i Device Shadow. Regeln kan då trigga när false ändras till true.  Fördel: Inga extra AWS-tjänster behövs. 
såfort ett meddeland publiceras till shadow/update så kommer IoT Core automatiskt att publicera vidare meddelande på shadow/update/documents. Billigast.

Nackdel: OBS att ett init värde måste skickas vid startup i firmware till Shadow som sätter alarm : false
då det annars är NULL. 

B. Flytta logiken till AWS (Mest flexibelt) ESP32 skickar bara rådata (temperatur). En IoT Rule jämför med Shadow och anropar Lambda vid avvikelse. Lambda sparar en tidsstämpel (t.ex. i DynamoDB) och larmar först när tiden gått ut.	Fördel: Lätt att ändra gränser i molnet utan att röra ESP32.
Nackdel: Mer kod och fler AWS-tjänster att koppla ihop.


- Ändra SetTemp via Amplify
görs via en function i App.tsx updateShadowSetTemp som gör en fetch till aws Lambda function
function URL : https://v6ttupcrqrn3ekwsdobpplfhra0ybedx.lambda-url.eu-north-1.on.aws/

Lambda funktionen(pythonkod) uppdaterar då när den triggas Shadow desired för SetTemp.

TODO: För testning är origin för Lambda funktionen iställd på allow * för Configure cross-origin resource sharing (CORS) 
Bör bytas ut mot amplify appens URL för att hindra access varifrån som helst!    

S3 bucket:
Amazon S3 (Simple Storage Service) är en molntjänst för att lagra filer på ett säkert och billigt sätt. Den är enormt skalbar och växer automatiskt i takt med att datamängden ökar – från några få filer till hur mycket sensordata som helst.

Så har jag byggt flödet:

För att slippa fylla databasen med gammal historik flyttas datan automatiskt till S3 i tre steg:
1. Ta emot och spara (IoT Core & DynamoDB): En IoT-regel tar emot temperaturvärden från enheten och sparar dem i en DynamoDB-databas med en tidsstämpel.
2. Flytta var 30:e minut (EventBridge & Lambda): En schemalagd funktion (Lambda) vaknar var 30:e minut via EventBridge.
 Den hämtar all data som är äldre än 30 minuter och sparar ihop den i en samlad .json-fil i S3.
3. Städa databasen (Lambda & TTL): När filen är sparad i S3 raderar funktionen de gamla raderna från databasen
 så att den hålls snabb och billig. Som extra säkerhet finns en automatisk tidsgräns (TTL) på 1 timme i databasen
 som städar bort gammal data ifall flytten någon gång skulle stoppas.

<img width="316" height="353" alt="s3bucketsaved" src="https://github.com/user-attachments/assets/06cb5004-3aac-4fcb-8bf9-9b41f94471f0" />



