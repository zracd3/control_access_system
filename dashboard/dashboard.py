from fastapi import FastAPI, Response
from fastapi.responses import HTMLResponse
from pydantic import BaseModel
from datetime import datetime
from typing import List
import sqlite3

app = FastAPI(title="Sistema de Asistencia Real")

DB_FILE = "asistencia.db"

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
            hora_esp32 TEXT
        )
    """)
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
    hora_actual = datetime.now().strftime("%Y-%m-%d %H:%M:%S")

    hora_esp32 = registro.tipo.strip()
    
    # Insertar el registro en la base de datos SQLite
    conn = sqlite3.connect(DB_FILE)
    cursor = conn.cursor()
    cursor.execute(
        "INSERT INTO marcas (huella_id, nombre, fecha_hora, hora_esp32) VALUES (?, ?, ?, ?)",
        (registro.huella_id, nombre_empleado, hora_actual, hora_esp32)
    )
    conn.commit()
    conn.close()
    
    print(f"[DB GUARDADO] {nombre_empleado} | Hora esp32: {hora_esp32}")
    return {"status": "ok", "guardado": True}

# 2. El endpoint acepta una Lista (List[WorkerEventSchema]) de objetos JSON
@app.post("/api/asistencia/sincronizar_todo")
def sincronizar_tabla_completa(lista_registros: List[WorkerEventSchema]):

    print("\n--- [DEBUG ESP32] DATOS RECIBIDOS ---")
    print(lista_registros)
    
    conn = sqlite3.connect("asistencia.db")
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
    cursor.execute("SELECT nombre, huella_id, fecha_hora, tipo FROM marcas ORDER BY id DESC")
    filas = cursor.fetchall()
    conn.close()
    
    # Generar las filas de la tabla en HTML dinámicamente
    tabla_html = ""
    for f in filas:
        tabla_html += f"<tr><td>{f[0]}</td><td>{f[1]}</td><td>{f[2]}</td><td>{f[3]}</td></tr>"
        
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
                <th>Fecha y Hora</th>
                <th>Tipo de Evento</th>
            </tr>
            {tabla_html}
        </table>
    </body>
    </html>
    """
    return html_content
