import random

words = ["error", "Error", "ERROR", "warning", "system", "testing", 
         "running", "network", "server", "client", "Kelvin", "\u212aelvin"]
domains = ["example.com", "test.org", "mail.net", "azienda.it"]

target_size = 8 * 1024 * 1024
lines = []
current_size = 0

random.seed(42)

while current_size < target_size:
    w1, w2 = random.choice(words), random.choice(words)
    email = f"{w1.lower()}{random.randint(1,99)}@{random.choice(domains)}"
    date = f"{random.randint(2000,2026):04d}-{random.randint(1,12):02d}-{random.randint(1,28):02d}"
    ip = f"{random.randint(1,255)}.{random.randint(0,255)}.{random.randint(0,255)}.{random.randint(1,254)}"
    num = str(random.randint(1000, 999999))
    
    line = f"{date} [{ip}] {w1} {w2} user={email} code={num}\n"
    lines.append(line)
    current_size += len(line.encode("utf-8"))

with open("test_8mb.txt", "w", encoding="utf-8") as f:
    f.writelines(lines)

print(f"Generato test_8mb.txt ({current_size / (1024*1024):.2f} MB)")
