Projektet är ESP32 firmware för att relgera temperatur vid en SetTemp (via ett relä) och 
kommunicera vidare via aws.  Hör ihop med repository https://github.com/mawall7/exempel2_amplify (för visualisering av data i React och 
styrning av SetTemp) 

Arkitektur: 

ESP32 ➔AWS IoT Topic ➔ IoT Rule ➔ Lambda / AppSync ➔ DynamoDB (Telemetry) ➔ React-grafen
