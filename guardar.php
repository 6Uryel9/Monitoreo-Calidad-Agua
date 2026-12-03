<?php
header("Content-Type: text/plain; charset=utf-8");

// ---- Configuración ----
$host  = "localhost";
$user  = "root";
$pass  = "";              // en XAMPP root no tiene contraseña por defecto
$db    = "calidad_agua";
$CLAVE = "agua2026";      // la misma que pongas en el ESP32

// ---- Validar clave ----
if (($_REQUEST["clave"] ?? "") !== $CLAVE) {
    http_response_code(403);
    exit("Clave incorrecta");
}

// ---- Leer valores (si alguno falta se guarda como NULL) ----
function numero($nombre) {
    if (!isset($_REQUEST[$nombre]) || $_REQUEST[$nombre] === "") return null;
    if (!is_numeric($_REQUEST[$nombre])) return null;
    return (float) $_REQUEST[$nombre];
}
$turbidez    = numero("turbidez");
$humedad     = numero("humedad");
$temperatura = numero("temperatura");

if ($turbidez === null && $humedad === null && $temperatura === null) {
    http_response_code(400);
    exit("No llegaron datos");
}

// ---- Guardar ----
mysqli_report(MYSQLI_REPORT_OFF);
$con = new mysqli($host, $user, $pass, $db);
if ($con->connect_error) {
    http_response_code(500);
    exit("Error de conexion a MySQL: " . $con->connect_error);
}

$stmt = $con->prepare("INSERT INTO lecturas (turbidez, humedad, temperatura) VALUES (?, ?, ?)");
$stmt->bind_param("ddd", $turbidez, $humedad, $temperatura);

if ($stmt->execute()) {
    echo "OK id=" . $stmt->insert_id;
} else {
    http_response_code(500);
    echo "Error al guardar: " . $stmt->error;
}
$stmt->close();
$con->close();
