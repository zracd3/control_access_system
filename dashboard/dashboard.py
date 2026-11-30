from fastapi import FastAPI
from fastapi.responses import HTMLResponse
from pydantic import BaseModel
from datetime import datetime
from typing import List, Optional
from html import escape
import re
import sqlite3

app = FastAPI(title="Sistema de Asistencia Real")

DB_FILE = "asistencia.db"

# El firmware nuevo manda la hora en su propio campo; el antiguo la metía dentro
# del campo 'tipo'. Este patrón permite distinguir ambos casos.
RE_HORA = re.compile(r"^\s*\d{1,2}:\d{2},?\s*$")


# --- CONFIGURACIÓN INICIAL DE LA BASE DE DATOS ---
def init_db():
    conn = sqlite3.connect(DB_FILE)
    cursor = conn.cursor()
    # Creamos la tabla de marcas si no existe
    cursor.execute("""
        CREATE TABLE IF NOT EXISTS marcas (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            huella_id INTEGER,
            nombre TEXT,
            fecha_hora TEXT,
            hora_esp32 TEXT,
            tipo TEXT
        )
    """)
    conn.commit()

    # Migración: bases creadas antes de que existiera la columna 'tipo'.
    # CREATE TABLE IF NOT EXISTS no modifica tablas ya creadas, así que hay que
    # agregar la columna explícitamente o el panel fallará al consultarla.
    columnas = {fila[1] for fila in cursor.execute("PRAGMA table_info(marcas)")}
    if "tipo" not in columnas:
        cursor.execute("ALTER TABLE marcas ADD COLUMN tipo TEXT")
        conn.commit()

    conn.close()


init_db()

# Lista fija de empleados autorizados
empleados_db = {
    1: "Carlos Gomez",
    2: "Ana Lopez",
    3: "Juan Perez"
}

server_flags = {
    "addId": [0, 0],  #ids de trabajadores a agregar
    "deleteId": [0, 0]   #ids de trabajadores a eliminar
}

class RegistroAsistencia(BaseModel):
    huella_id: int
    tipo: str
    hora: Optional[str] = None

class WorkerEventSchema(BaseModel):
    id_empleado: str
    events: str

# --- RUTA 1: GET - Sincronizar empleados (Para el ESP32) ---
@app.get("/api/sincronizar")
def sincronizar_empleados():
    # Convertimos el diccionario a una lista formateada para el ESP32
    return [{"id": k, "nombre": v, "huella_id": k} for k, v in empleados_db.items()]

# --- RUTA : GET - Sincronizar banderas (Para el ESP32) ---
@app.get("/api/sincronizarBanderas")
def sincronizar_banderas():
    # Convertimos el diccionario a una lista formateada para el ESP32
    return server_flags

# --- RUTA 2: POST - Guardar marcas en SQLite (Desde el ESP32) ---
@app.post("/api/asistencia")
def registrar_asistencia(registro: RegistroAsistencia):
    nombre_empleado = empleados_db.get(registro.huella_id, "Desconocido")
    fecha_servidor = datetime.now().strftime("%Y-%m-%d %H:%M:%S")

    # Separamos los dos datos que llegan del ESP32: tipo de evento y hora.
    tipo_recibido = (registro.tipo or "").strip()
    hora_recibida = (registro.hora or "").strip()

    # Compatibilidad con firmware antiguo: enviaba "HH:MM," dentro de 'tipo'
    # y no mandaba el campo 'hora'.
    if not hora_recibida and RE_HORA.match(tipo_recibido):
        hora_recibida = tipo_recibido
        tipo_recibido = ""

    # Normalizamos "08:31," -> "08:31"
    hora_esp32 = hora_recibida.rstrip(",").strip()
    tipo_evento = tipo_recibido.upper()

    # Insertar el registro en la base de datos SQLite
    conn = sqlite3.connect(DB_FILE)
    cursor = conn.cursor()
    cursor.execute(
        "INSERT INTO marcas (huella_id, nombre, fecha_hora, hora_esp32, tipo) "
        "VALUES (?, ?, ?, ?, ?)",
        (registro.huella_id, nombre_empleado, fecha_servidor, hora_esp32, tipo_evento)
    )
    conn.commit()
    conn.close()

    print(f"[DB GUARDADO] {nombre_empleado} | {tipo_evento or '-'} | Hora esp32: {hora_esp32 or '-'}")
    return {"status": "ok", "guardado": True}

# 2. El endpoint acepta una Lista (List[WorkerEventSchema]) de objetos JSON
@app.post("/api/asistencia/sincronizar_todo")
def sincronizar_tabla_completa(lista_registros: List[WorkerEventSchema]):

    print("\n--- [DEBUG ESP32] DATOS RECIBIDOS ---")
    print(lista_registros)
    
    conn = sqlite3.connect(DB_FILE)
    cursor = conn.cursor()

    cursor.execute("""
        CREATE TABLE IF NOT EXISTS marcas_historicas (
            id INTEGER PRIMARY KEY AUTOINCREMENT,
            id_empleado TEXT NOT NULL,
            eventos_acumulados TEXT,
            fecha_sincronizacion TEXT
        )
    """)
    
    registros_procesados = 0
    
    # Iteramos secuencialmente sobre cada trabajador enviado en la lista
    for registro in lista_registros:
        # Ignorar si el ESP32 envió un registro sin eventos acumulados
        if not registro.events.strip():
            continue
           
        # Aquí puedes procesar la cadena (separar por comas para buscar el último movimiento)
        # o guardar la tira completa directamente en tu base de datos histórica.
        cursor.execute("""
            INSERT INTO marcas_historicas (id_empleado, eventos_acumulados, fecha_sincronizacion) 
            VALUES (?, ?, datetime('now', 'localtime'))
        """, (registro.id_empleado, registro.events))
        
        registros_procesados += 1
        
    conn.commit()
    conn.close()
    
    print(f"[POST COMPLETO] Se sincronizaron eventos de {registros_procesados} trabajadores.")
    return {"status": "success", "items_procesados": registros_procesados}

# --- RUTA 3: GET - Página Web para ver los resultados ---
@app.get("/", response_class=HTMLResponse)
def pagina_monitoreo():
    # Leer todos los registros de la base de datos
    conn = sqlite3.connect(DB_FILE)
    cursor = conn.cursor()
    cursor.execute(
        "SELECT nombre, huella_id, fecha_hora, tipo, hora_esp32 "
        "FROM marcas ORDER BY id DESC"
    )
    filas = cursor.fetchall()
    conn.close()
    
    # Generar las filas de la tabla en HTML dinámicamente
    # 'tipo' viene del cliente, por lo que se escapa antes de insertarlo en el HTML.
    tabla_html = ""
    for f in filas:
        nombre, huella_id, fecha_hora, tipo, hora_esp32 = f
        tabla_html += (
            f"<tr><td>{escape(str(nombre))}</td>"
            f"<td>{escape(str(huella_id))}</td>"
            f"<td>{escape(str(fecha_hora))}</td>"
            f"<td>{escape(tipo) if tipo else '-'}</td>"
            f"<td>{escape(hora_esp32) if hora_esp32 else '-'}</td></tr>"
        )
        
    # Estructura de la página Web (HTML + CSS básico)
    html_content = f"""
    <!DOCTYPE html>
    <html>
    <head>
        <title>Panel de Asistencia</title>
        <meta charset="utf-8">
        <style>
            body {{ font-family: Arial, sans-serif; margin: 40px; background-color: #f4f7f6; }}
            h2 {{ color: #333; }}
            table {{ width: 100%; border-collapse: collapse; margin-top: 20px; background: white; }}
            th, td {{ padding: 12px; text-align: left; border-bottom: 1px solid #ddd; }}
            th {{ background-color: #00b4d8; color: white; }}
            tr:hover {{ background-color: #f1f1f1; }}
            .btn-refresh {{ padding: 10px 15px; background: #0077b6; color: white; border: none; cursor: pointer; border-radius: 4px; }}
        </style>
    </head>
    <body>
        <h2>Panel de Monitoreo de Asistencia (ESP32)</h2>
        <button class="btn-refresh" onclick="location.reload()">Actualizar Panel</button>
        <table>
            <tr>
                <th>Empleado</th>
                <th>ID Huella</th>
                <th>Fecha y Hora (servidor)</th>
                <th>Tipo de Evento</th>
                <th>Hora (ESP32)</th>
            </tr>
            {tabla_html}
        </table>
    </body>
    </html>
    """
    return html_content
